// The ESP32 side of the extra screens: the module, the events, the audio tap and
// the task that animates what is visible. The task also does the FFT, on core 0
// at low priority, so that audio on core 1 never waits for it.
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_audio.h"
#include "aka_events.h"
#include "aka_extra_priv.h"
#include "aka_mode.h"
#include "aka_module.h"
#include "aka_power.h"
#include "aka_sd.h"
#include "aka_session.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

// Right after aka_ui (200), so that the splash is up while the rest starts.
#define MODULE_PRIORITY 201
// Before the card is first mounted (100).
#define EARLY_PRIORITY 90
// Below the UI task, which draws what this one asks for.
#define TASK_PRIORITY 2
#define TASK_CORE 0
#define TASK_STACK_BYTES 4096
#define POST_TIMEOUT_MS 20
#define US_PER_MS 1000
// Percent an hour: below this the gauge's rate says nothing about the time left.
#define MIN_CHARGE_RATE 5.0f

static const char *TAG = "screens";

typedef struct {
    aka_extra_ring_t ring; // written by the audio tap
    aka_extra_fft_t fft;   // this and the next: the animation task only
    aka_extra_analyzer_t analyzer;
} meter_t;

static meter_t *meter; // in PSRAM, made at boot
static TaskHandle_t task;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static aka_extra_levels_t levels; // guarded by the port lock
static atomic_bool meter_restart;
static atomic_bool card_failed; // SD_ERROR came while booting

uint32_t aka_extra_port_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

void aka_extra_port_lock(void)
{
    portENTER_CRITICAL(&mux);
}

void aka_extra_port_unlock(void)
{
    portEXIT_CRITICAL(&mux);
}

void aka_extra_port_wake(void)
{
    if (task != NULL) {
        xTaskNotifyGive(task);
    }
}

const char *aka_extra_port_version(void)
{
    return esp_app_get_description()->version;
}

bool aka_extra_port_idle(void)
{
    // Too big for the event task's stack.
    aka_session_info_t *info = malloc(sizeof(*info));
    if (info == NULL) {
        return false;
    }
    const bool idle = aka_session_info(info) != ESP_OK || info->state == AKA_SESSION_STOPPED;
    free(info);
    return idle;
}

bool aka_extra_port_sd_mounted(void)
{
    return aka_sd_is_mounted();
}

int aka_extra_port_battery_percent(void)
{
    return aka_power_status().soc_percent;
}

int aka_extra_port_minutes_to_full(void)
{
    const aka_power_status_t power = aka_power_status();
    if (power.soc_percent == AKA_SOC_UNKNOWN || power.rate_percent_per_h < MIN_CHARGE_RATE) {
        return -1;
    }
    return (int)((float)(100 - power.soc_percent) * 60.0f / power.rate_percent_per_h + 0.5f);
}

const char *aka_extra_port_mode(void)
{
    return aka_mode_current();
}

// Later components turn their sources on with their own Kconfig options.
unsigned aka_extra_port_sources(void)
{
    unsigned built = 1u << AKA_EXTRA_SOURCE_LOCAL;
#if CONFIG_AKA_AIRPLAY
    built |= 1u << AKA_EXTRA_SOURCE_AIRPLAY;
#endif
#if CONFIG_AKA_USB_AVAILABLE
    built |= 1u << AKA_EXTRA_SOURCE_USB;
#endif
#if CONFIG_AKA_NET_LYRION
    built |= 1u << AKA_EXTRA_SOURCE_LYRION;
#endif
#if CONFIG_AKA_NET_SNAPCAST
    built |= 1u << AKA_EXTRA_SOURCE_SNAPCAST;
#endif
#if CONFIG_AKA_SPOTIFY
    built |= 1u << AKA_EXTRA_SOURCE_SPOTIFY;
#endif
    return built;
}

void aka_extra_port_post_source(const char *mode)
{
    aka_event_source_select_t payload = {0};
    snprintf(payload.mode, sizeof(payload.mode), "%s", mode);
    const esp_err_t err = esp_event_post(AKA_EVENT, AKA_EVENT_SOURCE_SELECT, &payload,
                                         sizeof(payload), pdMS_TO_TICKS(POST_TIMEOUT_MS));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "source select lost rc=%s", esp_err_to_name(err));
    }
}

// Runs in the audio feed task: copies and returns.
static void tap(void *ctx, const int32_t *frames, size_t n)
{
    aka_extra_ring_push(ctx, frames, n);
}

static void publish(const aka_extra_levels_t *next)
{
    portENTER_CRITICAL(&mux);
    levels = *next;
    portEXIT_CRITICAL(&mux);
}

void aka_extra_port_meter(bool on)
{
    if (meter == NULL) {
        return;
    }
    const aka_extra_levels_t empty = {0};
    publish(&empty); // no picture from the last visit
    if (on) {
        atomic_store(&meter_restart, true);
    }
    const esp_err_t err = on ? aka_audio_add_tap(tap, &meter->ring)
                             : aka_audio_remove_tap(tap, &meter->ring);
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        ESP_LOGE(TAG, "audio tap rc=%s", esp_err_to_name(err));
    }
}

aka_extra_levels_t aka_extra_port_levels(void)
{
    portENTER_CRITICAL(&mux);
    const aka_extra_levels_t copy = levels;
    portEXIT_CRITICAL(&mux);
    return copy;
}

static void measure(void)
{
    if (meter == NULL) {
        return;
    }
    if (atomic_exchange(&meter_restart, false)) {
        memset(&meter->analyzer, 0, sizeof(meter->analyzer));
        meter->analyzer.seen = atomic_load(&meter->ring.written);
    }
    const aka_extra_levels_t next = aka_extra_analyze(&meter->analyzer, &meter->fft, &meter->ring,
                                                      aka_extra_port_now_ms());
    publish(&next);
}

static void animate_task(void *arg)
{
    (void)arg;
    uint32_t next_ms = 0;
    for (;;) {
        const uint32_t period = aka_extra_tick_period_ms();
        if (period == 0) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            next_ms = aka_extra_port_now_ms();
            continue;
        }
        const int32_t left = (int32_t)(next_ms - aka_extra_port_now_ms());
        if (left > 0) {
            // Woken early: what is visible has changed, so look again.
            if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(left)) != 0) {
                continue;
            }
        }
        if (aka_extra_listening()) {
            measure();
        }
        // A screen that only listens to the levels draws in its own time.
        if (aka_extra_tick_draws()) {
            aka_ui_redraw();
        }
        next_ms += period;
        // After a stall, carry on from now instead of catching up in a burst.
        if ((int32_t)(next_ms - aka_extra_port_now_ms()) < 0) {
            next_ms = aka_extra_port_now_ms() + period;
        }
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    aka_extra_event((aka_event_id_t)id, data);
}

static void on_early_sd_error(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;
    atomic_store(&card_failed, true);
}

// A card that fails at boot says so before the UI is there to show it.
static esp_err_t early_init(void)
{
    return esp_event_handler_register(AKA_EVENT, AKA_EVENT_SD_ERROR, on_early_sd_error, NULL);
}

// What early_init() heard is shown now, and the module's own handler takes over.
static void show_boot_card_error(void)
{
    const esp_err_t err = esp_event_handler_unregister(AKA_EVENT, AKA_EVENT_SD_ERROR,
                                                       on_early_sd_error);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "event handler rc=%s", esp_err_to_name(err));
    }
    if (atomic_load(&card_failed) && !aka_sd_is_mounted()) {
        (void)aka_ui_error("E01"); // a failure is logged by the UI
    }
}

static esp_err_t screens_init(void)
{
    meter = heap_caps_calloc(1, sizeof(*meter), MALLOC_CAP_SPIRAM);
    if (meter != NULL) {
        aka_extra_fft_init(&meter->fft);
    } else {
        ESP_LOGE(TAG, "no memory for the meters");
    }
    if (xTaskCreatePinnedToCore(animate_task, "screens", TASK_STACK_BYTES, NULL, TASK_PRIORITY,
                                &task, TASK_CORE)
        != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t err = esp_event_handler_register(AKA_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "event handler rc=%s", esp_err_to_name(err));
    }
    if (!aka_extra_console_chained()) {
        ESP_LOGE(TAG, "`ui` command not chained");
    }
    aka_extra_splash_start();
    show_boot_card_error(); // under the splash until that goes
    return err != ESP_OK ? err : meter != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

AKA_MODULE(screens_early, early_init, EARLY_PRIORITY);
AKA_MODULE(screens, screens_init, MODULE_PRIORITY);
