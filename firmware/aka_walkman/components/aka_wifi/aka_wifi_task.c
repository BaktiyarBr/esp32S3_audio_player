// aka_wifi on the board: the task that takes every decision, the public calls,
// the "setup" mode, the `Wi-Fi` settings row and the module.
#include <stdatomic.h>
#include <string.h>

#include "aka_events.h"
#include "aka_mode.h"
#include "aka_module.h"
#include "aka_settings.h"
#include "aka_ui.h"
#include "aka_wifi_board.h"
#include "aka_wifi_priv.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TAG AKA_WIFI_TAG
// After the UI and the settings, before aka_mode (860) may start "setup".
#define MODULE_PRIORITY 840
#define TASK_PRIORITY 3
#define TASK_CORE 0
// In PSRAM: flash writes leave the cache on (see the console's task).
#define TASK_STACK_BYTES 8192
#define QUEUE_LENGTH 16
#define SEND_WAIT_MS 50
#define POST_WAIT_MS 20
#define SETUP_STOP_WAIT_MS 3000
#define POLL_MS 20
#define US_PER_MS 1000
#define ROW_ORDER 45 // among the first five rows of the settings menu
#define SETUP_INTERNAL_KB 50

AKA_SETTING(wifi_on, BOOL, 0, 0, 1, 0);
AKA_SETTING_ITEM(wifi_on, "Wi-Fi", ROW_ORDER);

static QueueHandle_t queue;
static StaticSemaphore_t status_memory;
static SemaphoreHandle_t status_lock;
static StaticSemaphore_t store_memory;
static SemaphoreHandle_t store_lock;
static atomic_bool wanted; // as last told by the core

// Before any module: another component may ask for Wi-Fi or its status early.
__attribute__((constructor)) static void create_locks(void)
{
    status_lock = xSemaphoreCreateMutexStatic(&status_memory);
    store_lock = xSemaphoreCreateMutexStatic(&store_memory);
}

void aka_wifi_port_lock(void)
{
    xSemaphoreTake(status_lock, portMAX_DELAY);
}

void aka_wifi_port_unlock(void)
{
    xSemaphoreGive(status_lock);
}

void aka_wifi_port_store_lock(void)
{
    xSemaphoreTake(store_lock, portMAX_DELAY);
}

void aka_wifi_port_store_unlock(void)
{
    xSemaphoreGive(store_lock);
}

void aka_wifi_port_sleep(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

esp_err_t aka_wifi_send(const aka_wifi_msg_t *msg)
{
    if (queue == NULL || xQueueSend(queue, msg, pdMS_TO_TICKS(SEND_WAIT_MS)) != pdTRUE) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static void wifi_task(void *arg)
{
    (void)arg;
    static aka_wifi_msg_t msg;
    for (;;) {
        const uint32_t deadline = aka_wifi_core_deadline();
        TickType_t wait = portMAX_DELAY;
        if (deadline != AKA_WIFI_NO_DEADLINE) {
            const int32_t left = (int32_t)(deadline - now_ms());
            wait = left > 0 ? pdMS_TO_TICKS(left) + 1 : 0;
        }
        if (xQueueReceive(queue, &msg, wait) != pdTRUE) {
            msg = (aka_wifi_msg_t){.type = AKA_WIFI_MSG_TICK};
        }
        if (msg.type == AKA_WIFI_MSG_SCANNED) {
            aka_wifi_driver_collect();
        }
        aka_wifi_core_handle(&msg, now_ms());
    }
}

// ---------------- public calls ----------------

static esp_err_t send_reason(aka_wifi_msg_type_t type, const char *reason)
{
    if (reason == NULL || reason[0] == '\0' || strlen(reason) > AKA_WIFI_REASON_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_wifi_msg_t msg = {.type = type};
    memcpy(msg.text, reason, strlen(reason));
    return aka_wifi_send(&msg);
}

esp_err_t aka_wifi_acquire(const char *reason)
{
    return send_reason(AKA_WIFI_MSG_ACQUIRE, reason);
}

esp_err_t aka_wifi_release(const char *reason)
{
    return send_reason(AKA_WIFI_MSG_RELEASE, reason);
}

bool aka_wifi_is_up(void)
{
    return aka_wifi_core_status().state == AKA_WIFI_UP;
}

void aka_wifi_streaming(bool on)
{
    const aka_wifi_msg_t msg = {.type = AKA_WIFI_MSG_STREAM, .flag = on};
    if (aka_wifi_send(&msg) != ESP_OK) {
        ESP_LOGW(TAG, "streaming not told");
    }
}

// ---------------- what the core asks for ----------------

static void post(int32_t id, const void *payload, size_t size)
{
    const esp_err_t err = esp_event_post(AKA_EVENT, id, payload, size,
                                         pdMS_TO_TICKS(POST_WAIT_MS));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "event %d not posted rc=%s", (int)id, esp_err_to_name(err));
    }
}

void aka_wifi_port_went_up(const char *ssid, uint32_t ip4)
{
    aka_event_wifi_up_t payload = {.ip4 = ip4};
    strncpy(payload.ssid, ssid, sizeof(payload.ssid) - 1);
    post(AKA_EVENT_WIFI_UP, &payload, sizeof(payload));
    ESP_LOGI(TAG, "task stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

void aka_wifi_port_went_down(int reason)
{
    const aka_event_wifi_down_t payload = {.reason = reason};
    post(AKA_EVENT_WIFI_DOWN, &payload, sizeof(payload));
}

void aka_wifi_port_wanted(bool on)
{
    atomic_store(&wanted, on); // first: the change event must find them equal
    const esp_err_t err = aka_settings_set_int("wifi_on", on);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "setting rc=%s", esp_err_to_name(err));
    }
}

void aka_wifi_port_notice(const char *text)
{
    const esp_err_t err = aka_ui_toast(text);
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "toast rc=%s", esp_err_to_name(err));
    }
}

void aka_wifi_port_leave_setup(void)
{
    if (strcmp(aka_mode_current(), "setup") != 0) {
        return;
    }
    const esp_err_t err = aka_mode_request(AKA_MODE_LOCAL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "leave setup rc=%s", esp_err_to_name(err));
    }
}

// ---------------- the "setup" mode ----------------

static esp_err_t setup_start(void)
{
    const aka_wifi_msg_t msg = {.type = AKA_WIFI_MSG_SETUP_ON};
    return aka_wifi_send(&msg);
}

static esp_err_t setup_stop(void)
{
    const aka_wifi_msg_t msg = {.type = AKA_WIFI_MSG_SETUP_OFF};
    ESP_RETURN_ON_ERROR(aka_wifi_send(&msg), TAG, "setup stop");
    for (int waited = 0; aka_wifi_core_status().ap && waited < SETUP_STOP_WAIT_MS;
         waited += POLL_MS) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
    return aka_wifi_core_status().ap ? ESP_ERR_TIMEOUT : ESP_OK;
}

AKA_MODE_STACK("setup", setup_start, setup_stop,
               {.wifi = true, .ble_ok = true, .internal_kb = SETUP_INTERNAL_KB});

// ---------------- what happens elsewhere (event loop task) ----------------

// Whether a network is what that mode is for: only there may the portal open by
// itself. A background job in the local or a USB mode opens nothing.
static bool network_mode(const char *mode)
{
    static const char *const OTHERS[] = {AKA_MODE_LOCAL, "setup", "usb_dac", "usb_storage"};
    for (size_t i = 0; i < sizeof(OTHERS) / sizeof(OTHERS[0]); i++) {
        if (strcmp(mode, OTHERS[i]) == 0) {
            return false;
        }
    }
    return true;
}

static void on_mode(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const char *mode = ((const aka_event_mode_t *)data)->new_mode;
    const aka_wifi_msg_t msg = {
        .type = AKA_WIFI_MSG_MODE,
        .flag = network_mode(mode),
    };
    if (aka_wifi_send(&msg) != ESP_OK) {
        ESP_LOGE(TAG, "mode change lost");
    }
}

// The settings row, or `settings set wifi_on`.
static void on_setting(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    if (strcmp(((const aka_event_setting_t *)data)->key, "wifi_on") != 0) {
        return;
    }
    int32_t on = 0;
    if (aka_settings_get_int("wifi_on", &on) != ESP_OK || (on != 0) == atomic_load(&wanted)) {
        return;
    }
    const aka_wifi_msg_t msg = {.type = on != 0 ? AKA_WIFI_MSG_CONNECT : AKA_WIFI_MSG_OFF};
    if (aka_wifi_send(&msg) != ESP_OK) {
        ESP_LOGE(TAG, "switch lost");
    }
}

// ---------------- boot ----------------

static esp_err_t wifi_init(void)
{
    aka_wifi_core_reset();
    queue = xQueueCreateWithCaps(QUEUE_LENGTH, sizeof(aka_wifi_msg_t),
                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (queue == NULL
        || xTaskCreatePinnedToCoreWithCaps(wifi_task, "aka_wifi", TASK_STACK_BYTES, NULL,
                                           TASK_PRIORITY, NULL, TASK_CORE,
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
               != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    // Wi-Fi is off after a start, whatever the row said last.
    const esp_err_t stored = aka_settings_set_int("wifi_on", 0);
    if (stored != ESP_OK) {
        ESP_LOGW(TAG, "setting rc=%s", esp_err_to_name(stored));
    }
    ESP_RETURN_ON_ERROR(
        esp_event_handler_register(AKA_EVENT, AKA_EVENT_MODE_CHANGED, on_mode, NULL), TAG,
        "events");
    return esp_event_handler_register(AKA_EVENT, AKA_EVENT_SETTING_CHANGED, on_setting, NULL);
}

AKA_MODULE(aka_wifi, wifi_init, MODULE_PRIORITY);
