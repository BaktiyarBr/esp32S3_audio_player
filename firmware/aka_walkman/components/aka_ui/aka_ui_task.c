// The UI task: it owns the core, takes messages from its queue and draws. Events
// from the rest of the firmware become messages or status icons here.
#include "aka_events.h"
#include "aka_module.h"
#include "aka_power.h"
#include "aka_sd.h"
#include "aka_ui_priv.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

// Core 0 at low priority, so that audio on core 1 never waits for it; just above
// the console, so that a command cannot read a half drawn frame.
#define TASK_PRIORITY 3
#define TASK_CORE 0
#define TASK_STACK_BYTES 6144
#define QUEUE_LENGTH 16
#define SEND_TIMEOUT_MS 20
#define SYNC_TIMEOUT_MS 1000
#define US_PER_MS 1000
// A service: after the drivers, before the screens that use it at boot.
#define SERVICE_PRIORITY 200

static const char *TAG = "ui";

static QueueHandle_t queue;
static SemaphoreHandle_t synced;
static TaskHandle_t task;

uint32_t aka_ui_port_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

void aka_ui_port_battery(int *percent, bool *charging)
{
    const aka_power_status_t status = aka_power_status();
    *percent = status.soc_percent;
    *charging = status.state == AKA_CHARGE_CHARGING;
}

esp_err_t aka_ui_port_send(const aka_ui_msg_t *msg)
{
    if (queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    // The UI task cannot wait for itself to make room.
    const TickType_t wait = xTaskGetCurrentTaskHandle() == task ? 0
                                                                : pdMS_TO_TICKS(SEND_TIMEOUT_MS);
    if (xQueueSend(queue, msg, wait) == pdTRUE) {
        return ESP_OK;
    }
    if (msg->type != AKA_UI_MSG_REDRAW) {
        ESP_LOGE(TAG, "message lost type=%d", (int)msg->type);
    }
    return ESP_ERR_TIMEOUT;
}

// Only one task waits at a time: the console.
esp_err_t aka_ui_port_sync(void)
{
    if (xTaskGetCurrentTaskHandle() == task) {
        return ESP_OK;
    }
    (void)xSemaphoreTake(synced, 0); // left over from a wait that timed out
    const aka_ui_msg_t msg = {.type = AKA_UI_MSG_SYNC};
    const esp_err_t err = aka_ui_port_send(&msg);
    if (err != ESP_OK) {
        return err;
    }
    return xSemaphoreTake(synced, pdMS_TO_TICKS(SYNC_TIMEOUT_MS)) == pdTRUE ? ESP_OK
                                                                            : ESP_ERR_TIMEOUT;
}

static void ui_task(void *arg)
{
    (void)arg;
    static aka_ui_t ui;
    static aka_ui_msg_t msg;
    ui = aka_ui_core_init(aka_ui_port_now_ms());
    for (;;) {
        const uint32_t wait_ms = aka_ui_core_wait_ms(&ui);
        // Rounded up, so that a deadline is not polled before it is due.
        const TickType_t ticks = (wait_ms + portTICK_PERIOD_MS - 1) / portTICK_PERIOD_MS;
        const bool received = xQueueReceive(queue, &msg, ticks) == pdTRUE;
        if (received) {
            ui = aka_ui_core_message(ui, &msg);
        }
        ui = aka_ui_core_tick(ui);
        if (received && msg.type == AKA_UI_MSG_SYNC) {
            // What the screens sent while handling the earlier messages is
            // behind the SYNC: let it through first.
            if (uxQueueMessagesWaiting(queue) == 0 || xQueueSend(queue, &msg, 0) != pdTRUE) {
                xSemaphoreGive(synced);
            }
        }
    }
}

static void send_key(const aka_event_key_t *key)
{
    const aka_ui_msg_t msg = {.type = AKA_UI_MSG_KEY, .key = *key};
    (void)aka_ui_port_send(&msg); // a lost key is logged there
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    switch (id) {
    case AKA_EVENT_KEY: send_key(data); break;
    case AKA_EVENT_SD_MOUNTED:
    case AKA_EVENT_SD_REMOVED:
    case AKA_EVENT_SD_ERROR: aka_ui_status_set(AKA_ICON_SD, aka_sd_is_mounted()); break;
    case AKA_EVENT_WIFI_UP: aka_ui_status_set(AKA_ICON_WIFI, true); break;
    case AKA_EVENT_WIFI_DOWN: aka_ui_status_set(AKA_ICON_WIFI, false); break;
    case AKA_EVENT_CHARGE_CHANGED: aka_ui_redraw(); break;
    case AKA_EVENT_LOCK_CHANGED: aka_ui_lock_set(((const aka_event_lock_t *)data)->locked); break;
    default: break;
    }
}

static esp_err_t ui_init(void)
{
    synced = xSemaphoreCreateBinary();
    queue = xQueueCreate(QUEUE_LENGTH, sizeof(aka_ui_msg_t));
    if (synced == NULL || queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreatePinnedToCore(ui_task, "ui", TASK_STACK_BYTES, NULL, TASK_PRIORITY, &task,
                                TASK_CORE)
        != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t err = esp_event_handler_register(AKA_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "event handler rc=%s", esp_err_to_name(err));
    }
    // The card may have been mounted before the handler was there.
    aka_ui_status_set(AKA_ICON_SD, aka_sd_is_mounted());
    return err;
}

AKA_MODULE(ui, ui_init, SERVICE_PRIORITY);
