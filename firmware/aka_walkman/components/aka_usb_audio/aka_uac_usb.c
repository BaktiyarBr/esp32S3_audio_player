// TinyUSB for the sound card, made to share an image with the mass storage role
// (aka_usb_msc): no TinyUSB class is enabled, and the class driver is handed to
// TinyUSB only while this mode is on. aka_usb_msc wraps the three descriptor
// callbacks below, and CMakeLists.txt gives its driver hook another name.
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "aka_uac_class.h"
#include "aka_uac_usb.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_pm.h"
#include "esp_private/usb_phy.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"
#include "tusb.h"

#define TAG "usb"
#define RHPORT 0
#define TASK_PRIORITY 6
#define TASK_CORE 0 // and the interrupt; the audio engine feeds from core 1
#define TASK_STACK_BYTES 4096
#define TASK_POLL_MS 20
#define RECONNECT_MS 100 // long enough for the host to see an unplug
#define DISCONNECT_MS 20
#define START_WAIT_MS 2000
#define STOP_WAIT_MS 3000 // below the mode manager's 5 s
#define LANGUAGE_EN 0x0409
#define STRING_CHARS 31

#ifdef CONFIG_AKA_USB_AUDIO_HIRES
#define HIRES true
#else
#define HIRES false
#endif

static atomic_bool active;
static atomic_bool stop_wanted;
static bool task_running;
static bool stack_up;
static StaticSemaphore_t ready_memory;
static StaticSemaphore_t ended_memory;
static SemaphoreHandle_t ready;
static SemaphoreHandle_t ended;
static usb_phy_handle_t phy;
static esp_pm_lock_handle_t no_sleep;
static esp_pm_lock_handle_t full_clock;
static uint8_t config_desc[AKA_UAC_CONFIG_DESC_MAX];

// ---------------- what TinyUSB asks for ----------------

// aka_usb_msc's hook under the name that CMakeLists.txt gives it, if it is in
// the image.
extern const usbd_class_driver_t *aka_msc_usbd_app_driver_get_cb(uint8_t *count)
    __attribute__((weak));

const usbd_class_driver_t *usbd_app_driver_get_cb(uint8_t *count)
{
    if (!atomic_load(&active) && aka_msc_usbd_app_driver_get_cb != NULL) {
        return aka_msc_usbd_app_driver_get_cb(count);
    }
    *count = atomic_load(&active) ? 1 : 0;
    return aka_uac_class_driver();
}

uint8_t const *tud_descriptor_device_cb(void)
{
    return aka_uac_device_desc;
}

uint8_t const *tud_descriptor_configuration_cb(uint8_t index)
{
    (void)index;
    return config_desc;
}

// UTF-16 with a header word, valid until the next call.
uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t language)
{
    (void)language;
    static uint16_t descriptor[1 + STRING_CHARS];
    char serial[13] = "000000000000";
    const char *text = NULL;
    size_t length = 1;
    if (index == 0) {
        descriptor[1] = LANGUAGE_EN;
    } else {
        uint8_t mac[6];
        if (index == 3 && esp_efuse_mac_get_default(mac) == ESP_OK) {
            snprintf(serial, sizeof(serial), "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2],
                     mac[3], mac[4], mac[5]);
        }
        text = index == 1 ? "aka" : index == 2 ? "aka_walkman" : index == 3 ? serial : NULL;
        if (text == NULL) {
            return NULL;
        }
        for (length = 0; length < STRING_CHARS && text[length] != '\0'; length++) {
            descriptor[1 + length] = (uint8_t)text[length];
        }
    }
    descriptor[0] = (uint16_t)(TUSB_DESC_STRING << 8 | (2 * length + 2));
    return descriptor;
}

// ---------------- the device task ----------------

static void usb_task(void *arg)
{
    (void)arg;
    const tusb_rhport_init_t init = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL};
    stack_up = tusb_rhport_init(RHPORT, &init); // the interrupt is this core's
    if (stack_up) {
        // The port was Serial/JTAG a moment ago: make the host look again.
        (void)tud_disconnect();
        vTaskDelay(pdMS_TO_TICKS(RECONNECT_MS));
        (void)tud_connect();
    }
    xSemaphoreGive(ready);
    while (stack_up && !atomic_load(&stop_wanted)) {
        tud_task_ext(TASK_POLL_MS, false);
    }
    if (stack_up) {
        (void)tud_disconnect();
        vTaskDelay(pdMS_TO_TICKS(DISCONNECT_MS));
        if (!tusb_deinit(RHPORT)) {
            ESP_LOGE(TAG, "tinyusb deinit failed");
        }
    }
    xSemaphoreGive(ended);
    vTaskDelete(NULL);
}

// ---------------- start and stop ----------------

static esp_err_t phy_take(void)
{
    const usb_phy_config_t config = {
        .controller = USB_PHY_CTRL_OTG, // the internal PHY: PIN_USB_DM and PIN_USB_DP
        .target = USB_PHY_TARGET_INT,
        .otg_mode = USB_OTG_MODE_DEVICE,
    };
    return usb_new_phy(&config, &phy);
}

static void phy_give_back(void)
{
    esp_err_t err = usb_del_phy(phy);
    // The pins stay with USB-OTG until Serial/JTAG claims them again.
    const usb_phy_config_t jtag = {.controller = USB_PHY_CTRL_SERIAL_JTAG,
                                   .target = USB_PHY_TARGET_INT};
    usb_phy_handle_t handle = NULL;
    if (err == ESP_OK) {
        err = usb_new_phy(&jtag, &handle);
    }
    if (err == ESP_OK) {
        err = usb_del_phy(handle);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "phy not returned rc=%s", esp_err_to_name(err));
    }
}

// Light sleep would end the transfers; a slow clock would starve the stream.
static void keep_awake(bool on)
{
    if (no_sleep == NULL
        && esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "usb_dac", &no_sleep) != ESP_OK) {
        no_sleep = NULL;
    }
    if (full_clock == NULL
        && esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "usb_dac", &full_clock) != ESP_OK) {
        full_clock = NULL;
    }
    const esp_pm_lock_handle_t locks[] = {no_sleep, full_clock};
    for (int i = 0; i < 2; i++) {
        if (locks[i] != NULL) {
            (void)(on ? esp_pm_lock_acquire(locks[i]) : esp_pm_lock_release(locks[i]));
        }
    }
}

static void release_all(void)
{
    atomic_store(&active, false);
    keep_awake(false);
    phy_give_back();
    aka_uac_class_stop();
}

// Everything before the task: descriptors, buffers, the port.
static esp_err_t prepare(const aka_uac_usb_config_t *config)
{
    const aka_uac_formats_t *formats = aka_uac_formats(HIRES);
    const size_t len = aka_uac_config_desc(formats, config_desc, sizeof(config_desc));
    if (len == 0) {
        return ESP_ERR_INVALID_SIZE;
    }
    const aka_uac_class_config_t class_config = {.formats = formats,
                                                 .config_desc = config_desc,
                                                 .config_len = len,
                                                 .ring = config->ring,
                                                 .feeder = config->feeder,
                                                 .windows = config->windows};
    esp_err_t err = aka_uac_class_start(&class_config);
    if (err != ESP_OK) {
        return err;
    }
    err = phy_take();
    if (err != ESP_OK) {
        aka_uac_class_stop();
    }
    return err;
}

esp_err_t aka_uac_usb_start(const aka_uac_usb_config_t *config)
{
    if (task_running) {
        return ESP_ERR_INVALID_STATE;
    }
    if (ready == NULL) {
        ready = xSemaphoreCreateBinaryStatic(&ready_memory);
        ended = xSemaphoreCreateBinaryStatic(&ended_memory);
    }
    const esp_err_t err = prepare(config);
    if (err != ESP_OK) {
        return err;
    }
    atomic_store(&active, true);
    atomic_store(&stop_wanted, false);
    keep_awake(true);
    (void)xSemaphoreTake(ready, 0);
    (void)xSemaphoreTake(ended, 0);
    if (xTaskCreatePinnedToCore(usb_task, "usb_dac", TASK_STACK_BYTES, NULL, TASK_PRIORITY, NULL,
                                TASK_CORE)
        != pdPASS) {
        release_all();
        return ESP_ERR_NO_MEM;
    }
    task_running = true;
    if (xSemaphoreTake(ready, pdMS_TO_TICKS(START_WAIT_MS)) != pdTRUE || !stack_up) {
        ESP_LOGE(TAG, "tinyusb did not start");
        const esp_err_t stopped = aka_uac_usb_stop();
        return stopped != ESP_OK ? stopped : ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t aka_uac_usb_stop(void)
{
    if (!task_running) {
        return ESP_OK;
    }
    atomic_store(&stop_wanted, true);
    if (xSemaphoreTake(ended, pdMS_TO_TICKS(STOP_WAIT_MS)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    task_running = false;
    release_all();
    return ESP_OK;
}

aka_uac_usb_state_t aka_uac_usb_state(void)
{
    aka_uac_usb_state_t state = {0};
    if (!atomic_load(&active)) {
        return state;
    }
    uint32_t generation = 0;
    const aka_uac_host_t host = aka_uac_class_host(&generation);
    const aka_uac_formats_t *formats = aka_uac_formats(HIRES);
    state.connected = tud_mounted() && !tud_suspended(); // suspended: no start-of-frame
    state.mute = host.mute;
    state.volume = host.volume;
    state.rate = host.rate;
    state.ring_overflows = aka_uac_class_dropped();
    state.format.generation = generation;
    if (host.alt > 0 && host.alt <= AKA_UAC_ALTS) {
        state.format.rate = host.rate;
        state.format.bits = formats->alt[host.alt - 1].bits;
        state.format.subslot = formats->alt[host.alt - 1].subslot;
        state.format.on = state.connected && aka_uac_rate_ok(formats, host.alt, host.rate);
    }
    return state;
}

void aka_uac_usb_set_missing(int32_t frames)
{
    aka_uac_class_set_missing(frames);
}
