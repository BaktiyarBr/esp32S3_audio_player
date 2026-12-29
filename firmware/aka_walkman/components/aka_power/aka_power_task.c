// The power task: watches the knob and reads the gauge every few seconds.
#include <stdatomic.h>

#include "aka_module.h"
#include "aka_power_hw.h"
#include "esp_log.h"
#include "esp_timer.h"

// Core 0, above the console and below audio.
#define TASK_PRIORITY 4
#define TASK_CORE 0
#define TASK_STACK_BYTES 4096
#define GAUGE_PERIOD_MS 5000
// How often the knob is looked at if its interrupt could not be set up.
#define KEY_POLL_MS 20
#define US_PER_MS 1000
// Starts after the shared I2C bus and event loop, before the features.
#define DRIVER_PRIORITY 110

static const char *TAG = "power";

static TaskHandle_t task;
static portMUX_TYPE status_lock = portMUX_INITIALIZER_UNLOCKED;
static aka_power_status_t latest = {.soc_percent = AKA_SOC_UNKNOWN, .state = AKA_CHARGE_UNKNOWN};
static atomic_bool monitoring;
// Written before the task starts, then only read by it.
static aka_power_key_t boot_key;

aka_power_status_t aka_power_status(void)
{
    portENTER_CRITICAL(&status_lock);
    const aka_power_status_t status = latest;
    portEXIT_CRITICAL(&status_lock);
    return status;
}

static void publish(aka_power_status_t status)
{
    portENTER_CRITICAL(&status_lock);
    latest = status;
    portEXIT_CRITICAL(&status_lock);
}

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

static TickType_t ticks_until_next(aka_power_key_t key, bool key_interrupt, bool reading,
                                   uint32_t next_read_ms)
{
    const uint32_t now = now_ms();
    uint32_t wait_ms = aka_power_key_wait_ms(key, now);
    if (reading) {
        const int32_t left = (int32_t)(next_read_ms - now);
        const uint32_t read_ms = left > 0 ? (uint32_t)left : 0;
        wait_ms = read_ms < wait_ms ? read_ms : wait_ms;
    }
    if (!key_interrupt && wait_ms > KEY_POLL_MS) {
        wait_ms = KEY_POLL_MS;
    }
    return wait_ms == AKA_POWER_NO_DEADLINE ? portMAX_DELAY : pdMS_TO_TICKS(wait_ms);
}

static void power_task(void *arg)
{
    (void)arg;
    const esp_err_t watch = aka_power_hw_key_watch(xTaskGetCurrentTaskHandle());
    const bool key_interrupt = watch == ESP_OK;
    if (!key_interrupt) {
        ESP_LOGE(TAG, "key interrupt rc=%s, polling", esp_err_to_name(watch));
    }
    aka_power_key_t key = boot_key;
    aka_power_battery_t battery = aka_power_battery_init();
    bool reading = false;
    uint32_t next_read_ms = 0;
    for (;;) {
        key = aka_power_key_update(key, aka_power_hw_key_low(), now_ms());
        if (!reading && atomic_load(&monitoring)) {
            reading = true;
            next_read_ms = now_ms();
        }
        if (reading && (int32_t)(now_ms() - next_read_ms) >= 0) {
            battery = aka_power_monitor_poll(battery, aka_power_hw_gauge_read, NULL);
            publish(battery.status);
            next_read_ms = now_ms() + GAUGE_PERIOD_MS;
        }
        // Woken early by a knob edge or the start of monitoring.
        ulTaskNotifyTake(pdTRUE, ticks_until_next(key, key_interrupt, reading, next_read_ms));
    }
}

static esp_err_t power_init(void)
{
    esp_err_t err = aka_power_hw_key_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "key pin rc=%s", esp_err_to_name(err));
        return err;
    }
    // The knob still held from switching on must not count as a press.
    boot_key = aka_power_key_init(aka_power_hw_key_low());

    // Without the gauge the knob still has to work.
    const esp_err_t gauge_err = aka_power_hw_gauge_init();
    if (gauge_err != ESP_OK) {
        ESP_LOGE(TAG, "gauge init rc=%s", esp_err_to_name(gauge_err));
    }

    if (xTaskCreatePinnedToCore(power_task, "power", TASK_STACK_BYTES, NULL, TASK_PRIORITY, &task,
                                TASK_CORE)
        != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return gauge_err;
}

static esp_err_t monitor_init(void)
{
    if (task == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    atomic_store(&monitoring, true);
    xTaskNotifyGive(task);
    return ESP_OK;
}

AKA_MODULE(power, power_init, DRIVER_PRIORITY);
AKA_MODULE(power_monitor, monitor_init, AKA_POWER_MONITOR_PRIORITY);
