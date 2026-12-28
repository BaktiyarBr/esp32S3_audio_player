// TinyUSB for one mass storage interface, made to share an image with another
// USB role (ticket 033): the class is an application driver with its own name
// space, so it needs no class option in tusb_config.h, and the descriptor
// callbacks are wrapped (CMakeLists.txt), so that another component may define
// them for its own mode. Only while this mode is on does anything here answer.
//
// The buffer is taken from the heap at the start: nothing of it is held while
// the mode is off.
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "aka_msc_bot.h"
#include "aka_msc_card.h"
#include "aka_msc_pipe.h"
#include "aka_msc_session.h"
#include "aka_msc_usb.h"
#include "aka_ui.h"
#include "class/msc/msc.h"
#include "device/usbd_pvt.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_pm.h"
#include "esp_private/usb_phy.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "tusb.h"

#define TAG AKA_MSC_TAG
#define RHPORT 0
#define TASK_PRIORITY 4 // above the UI, which only has to draw now and then
#define TASK_CORE 0
#define TASK_STACK_BYTES 4096
#define TASK_POLL_MS 20
#define RECONNECT_MS 100  // long enough for the computer to see an unplug
#define DISCONNECT_MS 20
#define START_WAIT_MS 2000
#define STOP_WAIT_MS 4000 // below the mode manager's 5 s
#define BUFFER_BYTES (CONFIG_AKA_USB_MSC_BUFFER_KB * 1024)

// Espressif's vendor id and TinyUSB's product id for mass storage alone.
#define USB_VID 0x303A
#define USB_PID 0x4002
#define EP_OUT 0x01
#define EP_IN 0x81
#define EP_BYTES 64     // full speed bulk
#define POWER_MA 500    // what the charger takes from J2
#define LANGUAGE_EN 0x0409
#define STRING_CHARS 31
#define MSC_REQUEST_MAX_LUN 0xFE
#define MSC_REQUEST_RESET 0xFF

static atomic_bool active;
static atomic_bool stop_wanted;
static bool task_running;
static bool stack_up; // TinyUSB started
static StaticSemaphore_t ready_memory;
static StaticSemaphore_t ended_memory;
static SemaphoreHandle_t ready;
static SemaphoreHandle_t ended;
static usb_phy_handle_t phy;
static esp_pm_lock_handle_t no_sleep;
static esp_pm_lock_handle_t full_clock;
static uint8_t *buffer;
static void (*on_ejected)(void);

// Used by the USB task only.
static aka_msc_bot_t bot;
static uint8_t ep_in;
static uint8_t ep_out;
static aka_msc_pipe_t transfers; // between the bot and the two endpoints

// ---------------- the card and the endpoints for aka_msc_bot.c ----------------

// One piece, as aka_msc_pipe.c asks for it.
static bool queue_transfer(void *ctx, bool in, uint8_t *data, uint32_t bytes)
{
    (void)ctx;
    const uint8_t endpoint = in ? ep_in : ep_out;
#if TUSB_VERSION_MINOR >= 21
    const bool queued = usbd_edpt_xfer(RHPORT, endpoint, data, (uint16_t)bytes, false);
#else
    const bool queued = usbd_edpt_xfer(RHPORT, endpoint, data, (uint16_t)bytes);
#endif
    if (!queued) {
        ESP_LOGE(TAG, "transfer not queued ep=0x%02x bytes=%u", endpoint, (unsigned)bytes);
    }
    return queued;
}

static void op_receive(void *ctx, uint8_t *data, uint32_t bytes)
{
    (void)ctx;
    aka_msc_pipe_queue(&transfers, false, data, bytes);
}

static void op_send(void *ctx, uint8_t *data, uint32_t bytes)
{
    (void)ctx;
    aka_msc_pipe_queue(&transfers, true, data, bytes);
}

static void op_stall(void *ctx, bool in)
{
    (void)ctx;
    usbd_edpt_stall(RHPORT, in ? ep_in : ep_out);
    aka_msc_pipe_stalled(&transfers, in);
}

static bool op_out_idle(void *ctx)
{
    (void)ctx;
    // TinyUSB says ready after any clear-halt, also with a receive still armed.
    return usbd_edpt_ready(RHPORT, ep_out) && !aka_msc_pipe_out_armed(&transfers);
}

static bool op_present(void *ctx)
{
    (void)ctx;
    return aka_msc_card_present();
}

static bool op_read(void *ctx, uint8_t *data, uint32_t lba, uint32_t count)
{
    (void)ctx;
    return aka_msc_card_read(data, lba, count);
}

static bool op_write(void *ctx, const uint8_t *data, uint32_t lba, uint32_t count)
{
    (void)ctx;
    return aka_msc_card_write(data, lba, count);
}

static void op_ejected(void *ctx)
{
    (void)ctx;
    ESP_LOGI(TAG, "msc ejected");
    on_ejected();
}

static const aka_msc_bot_ops_t BOT_OPS = {
    .receive = op_receive,
    .send = op_send,
    .stall = op_stall,
    .out_idle = op_out_idle,
    .present = op_present,
    .read = op_read,
    .write = op_write,
    .ejected = op_ejected,
};

// ---------------- the class driver ----------------

static void driver_init(void) {}

static bool driver_deinit(void)
{
    return true;
}

static void driver_reset(uint8_t rhport)
{
    (void)rhport;
    aka_msc_pipe_bus_reset(&transfers);
    aka_msc_bot_reset(&bot);
}

static uint16_t driver_open(uint8_t rhport, const tusb_desc_interface_t *interface,
                            uint16_t max_len)
{
    const uint16_t length = sizeof(tusb_desc_interface_t) + 2 * sizeof(tusb_desc_endpoint_t);
    if (interface->bInterfaceClass != TUSB_CLASS_MSC || max_len < length
        || !usbd_open_edpt_pair(rhport, tu_desc_next(interface), 2, TUSB_XFER_BULK, &ep_out,
                                &ep_in)) {
        return 0;
    }
    aka_msc_bot_open(&bot);
    aka_ui_redraw(); // the screen says that the computer is there
    return length;
}

static bool driver_control(uint8_t rhport, uint8_t stage, const tusb_control_request_t *request)
{
    if (stage != CONTROL_STAGE_SETUP) {
        return true;
    }
    if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_STANDARD) {
        if (request->bmRequestType_bit.recipient == TUSB_REQ_RCPT_ENDPOINT
            && request->bRequest == TUSB_REQ_CLEAR_FEATURE
            && request->wValue == TUSB_REQ_FEATURE_EDPT_HALT) {
            aka_msc_bot_halt_cleared(&bot, tu_u16_low(request->wIndex) == ep_in);
        }
        if (request->bmRequestType_bit.recipient == TUSB_REQ_RCPT_ENDPOINT
            && request->bRequest == TUSB_REQ_SET_FEATURE
            && request->wValue == TUSB_REQ_FEATURE_EDPT_HALT) {
            aka_msc_pipe_stalled(&transfers, tu_u16_low(request->wIndex) == ep_in);
        }
        // TinyUSB answers SET_INTERFACE and GET_INTERFACE only if they are refused here.
        return request->bmRequestType_bit.recipient == TUSB_REQ_RCPT_ENDPOINT;
    }
    if (request->bmRequestType_bit.type != TUSB_REQ_TYPE_CLASS) {
        return false;
    }
    if (request->bRequest == MSC_REQUEST_RESET && request->wLength == 0) {
        aka_msc_pipe_class_reset(&transfers);
        aka_msc_bot_reset(&bot);
        return tud_control_status(rhport, request);
    }
    if (request->bRequest == MSC_REQUEST_MAX_LUN && request->wLength == 1) {
        static uint8_t last_lun = 0; // one drive
        return tud_control_xfer(rhport, request, &last_lun, 1);
    }
    return false;
}

static bool driver_xfer(uint8_t rhport, uint8_t endpoint, xfer_result_t result, uint32_t bytes)
{
    (void)rhport;
    (void)result;
    aka_msc_pipe_done(&transfers, endpoint == ep_in, bytes);
    return true;
}

static const usbd_class_driver_t DRIVER = {
    .name = "aka_msc",
    .init = driver_init,
    .deinit = driver_deinit,
    .reset = driver_reset,
    .open = driver_open,
    .control_xfer_cb = driver_control,
    .xfer_cb = driver_xfer,
};

usbd_class_driver_t const *usbd_app_driver_get_cb(uint8_t *count)
{
    *count = atomic_load(&active) ? 1 : 0;
    return &DRIVER;
}

// ---------------- descriptors ----------------

static const tusb_desc_device_t DEVICE_DESCRIPTOR = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = USB_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1,
};

// Self-powered, as the board has a battery; VBUS cannot be sensed.
static const uint8_t CONFIGURATION_DESCRIPTOR[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN,
                          TUSB_DESC_CONFIG_ATT_SELF_POWERED, POWER_MA),
    TUD_MSC_DESCRIPTOR(0, 0, EP_OUT, EP_IN, EP_BYTES),
};

// UTF-16 with a header word, valid until the next call.
static const uint16_t *string_descriptor(uint8_t index)
{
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

// What TinyUSB calls; __real_ is what another component defines, if one does.
uint8_t const *__real_tud_descriptor_device_cb(void) __attribute__((weak));
uint8_t const *__real_tud_descriptor_configuration_cb(uint8_t index) __attribute__((weak));
uint16_t const *__real_tud_descriptor_string_cb(uint8_t index, uint16_t language)
    __attribute__((weak));
uint8_t const *__wrap_tud_descriptor_device_cb(void);
uint8_t const *__wrap_tud_descriptor_configuration_cb(uint8_t index);
uint16_t const *__wrap_tud_descriptor_string_cb(uint8_t index, uint16_t language);

uint8_t const *__wrap_tud_descriptor_device_cb(void)
{
    if (!atomic_load(&active) && __real_tud_descriptor_device_cb != NULL) {
        return __real_tud_descriptor_device_cb();
    }
    return (uint8_t const *)&DEVICE_DESCRIPTOR;
}

uint8_t const *__wrap_tud_descriptor_configuration_cb(uint8_t index)
{
    if (!atomic_load(&active) && __real_tud_descriptor_configuration_cb != NULL) {
        return __real_tud_descriptor_configuration_cb(index);
    }
    return CONFIGURATION_DESCRIPTOR;
}

uint16_t const *__wrap_tud_descriptor_string_cb(uint8_t index, uint16_t language)
{
    if (!atomic_load(&active) && __real_tud_descriptor_string_cb != NULL) {
        return __real_tud_descriptor_string_cb(index, language);
    }
    return string_descriptor(index);
}

// ---------------- the device task ----------------

static void usb_task(void *arg)
{
    (void)arg;
    const tusb_rhport_init_t init = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL};
    stack_up = tusb_rhport_init(RHPORT, &init); // the interrupt is this core's
    if (stack_up) {
        // The port was Serial/JTAG a moment ago: make the computer look again.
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
    ESP_LOGI(TAG, "msc task stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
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

// Light sleep would end the transfers. A slower CPU clock halves them: the
// controller is fed by an interrupt every 128 bytes, and with the clock free to
// drop between two of them a read ran at 0.47 MB/s instead of 0.94.
static void keep_awake(bool on)
{
    if (no_sleep == NULL
        && esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "usb_msc", &no_sleep) != ESP_OK) {
        no_sleep = NULL;
    }
    if (full_clock == NULL
        && esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "usb_msc", &full_clock) != ESP_OK) {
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
    heap_caps_free(buffer);
    buffer = NULL;
}

esp_err_t aka_msc_usb_start(uint32_t sectors, void (*ejected)(void))
{
    if (task_running) {
        return ESP_ERR_INVALID_STATE;
    }
    if (ready == NULL) {
        ready = xSemaphoreCreateBinaryStatic(&ready_memory);
        ended = xSemaphoreCreateBinaryStatic(&ended_memory);
    }
    buffer = heap_caps_malloc(BUFFER_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (buffer == NULL) {
        return ESP_ERR_NO_MEM;
    }
    on_ejected = ejected;
    aka_msc_bot_init(&bot, &BOT_OPS, NULL, buffer, BUFFER_BYTES, sectors);
    aka_msc_pipe_init(&transfers, queue_transfer, NULL, &bot, buffer);
    const esp_err_t err = phy_take();
    if (err != ESP_OK) {
        heap_caps_free(buffer);
        buffer = NULL;
        return err;
    }
    atomic_store(&active, true);
    atomic_store(&stop_wanted, false);
    keep_awake(true);
    (void)xSemaphoreTake(ready, 0);
    (void)xSemaphoreTake(ended, 0);
    if (xTaskCreatePinnedToCore(usb_task, "usb_msc", TASK_STACK_BYTES, NULL, TASK_PRIORITY, NULL,
                                TASK_CORE)
        != pdPASS) {
        release_all();
        return ESP_ERR_NO_MEM;
    }
    task_running = true;
    if (xSemaphoreTake(ready, pdMS_TO_TICKS(START_WAIT_MS)) != pdTRUE || !stack_up) {
        ESP_LOGE(TAG, "tinyusb did not start");
        (void)aka_msc_usb_stop();
        return ESP_FAIL;
    }
    return ESP_OK;
}

bool aka_msc_usb_stop(void)
{
    if (!task_running) {
        return true;
    }
    atomic_store(&stop_wanted, true);
    if (xSemaphoreTake(ended, pdMS_TO_TICKS(STOP_WAIT_MS)) != pdTRUE) {
        return false;
    }
    task_running = false;
    release_all();
    return true;
}

bool aka_msc_usb_connected(void)
{
    return atomic_load(&active) && tud_mounted();
}
