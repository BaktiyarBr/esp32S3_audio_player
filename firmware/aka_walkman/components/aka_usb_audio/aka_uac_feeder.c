#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "aka_dsp.h"
#include "aka_player.h"
#include "aka_session.h"
#include "aka_uac_feeder.h"
#include "aka_uac_port.h"
#include "aka_uac_screen.h"
#include "aka_uac_sink.h"
#include "aka_uac_usb.h"
#include "aka_ui.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TAG "usb"
#define SOURCE "usb_dac"
// In PSRAM; 170 ms at 192 kHz, more than opening the output takes, so that a
// stream that starts counts no packets as dropped.
#define RING_BYTES (128 * 1024)
#define TASK_STACK_BYTES 5120
#define TASK_PRIORITY (configMAX_PRIORITIES - 5) // below the engine's feed task
#define TASK_CORE 1
#define IDLE_WAIT_MS 5
#define REPORT_MS 200
#define STATS_LOG_MS 60000
#define NO_HOST_MS 5000
#define SILENCE_WAIT_MS 1000
#define END_WAIT_MS 500
// After a host connects, the loudness comes up over about 600 ms: nothing that
// it sends starts at full strength.
#define RAMP_DB 30
#define RAMP_STEP_MS 20
// The DAC's volume is written again this often: `vol`, a settings change and a
// restart of the DAC all set it to the player's own volume, above the host's.
#define VOLUME_REAPPLY_MS 100

typedef struct {
    aka_uac_stream_t stream;
    aka_uac_ring_t ring;
    uint8_t ring_data[RING_BYTES];
    aka_session_info_t info;
} memory_t;

typedef struct {
    bool connected;
    bool no_host_logged;
    uint32_t lost_ms; // when the host went
    uint32_t report_ms;
    uint32_t stats_ms;
    uint32_t ramp_ms;
    int ramp_db; // still to come up
    uint32_t volume_ms; // when the DAC's volume was written last
    float dac_db;
} feeder_t;

static memory_t *memory;
static aka_session_t *session;
static TaskHandle_t task;
static StaticSemaphore_t silenced_memory;
static StaticSemaphore_t ended_memory;
static SemaphoreHandle_t silenced;
static SemaphoreHandle_t ended;
static atomic_bool silence_wanted;
static atomic_bool quit_wanted;
static StaticSemaphore_t control_memory;
static SemaphoreHandle_t control; // start and stop, one at a time
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static aka_uac_stats_t shared_stats; // under `lock`

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

// ---------------- loudness ----------------

static void apply_loudness(feeder_t *f, const aka_uac_usb_state_t *usb, uint32_t now)
{
    if (f->ramp_db > 0 && memory->stream.phase == AKA_UAC_PLAYING
        && now - f->ramp_ms >= RAMP_STEP_MS) {
        f->ramp_ms = now;
        f->ramp_db--;
    }
    // The player's own volume is the loudest the host gets.
    const float ceiling = aka_dsp_volume_db(aka_dsp_volume());
    const float db = aka_uac_dac_db(ceiling, usb->volume, f->ramp_db);
    if (db != f->dac_db || now - f->volume_ms >= VOLUME_REAPPLY_MS) {
        f->dac_db = db;
        f->volume_ms = now;
        aka_uac_sink_volume(db);
    }
    aka_uac_sink_mute(usb->mute);
}

// ---------------- what is told ----------------

static void publish(const aka_uac_usb_state_t *usb, bool playing)
{
    aka_session_info_t *info = &memory->info;
    memset(info, 0, sizeof(*info));
    snprintf(info->title, sizeof(info->title), "USB DAC");
    if (usb->format.on) {
        char rate[8];
        aka_uac_rate_text(usb->format.rate, rate, sizeof(rate));
        snprintf(info->format, sizeof(info->format), "PCM %u/%s", (unsigned)usb->format.bits,
                 rate);
    }
    // Never stopped: the charging screen must not cover this mode.
    info->state = playing ? AKA_SESSION_PLAYING : AKA_SESSION_PAUSED;
    (void)aka_session_publish(session, info);
}

static void log_stats(aka_uac_stats_t stats)
{
    ESP_LOGI(TAG,
             "uac stats underruns=%" PRIu32 " overflows=%" PRIu32 " buffered_ms=%" PRIu32
             " latency_ms=%" PRIu32,
             stats.underruns, stats.overflows, stats.buffered_ms, stats.latency_ms);
}

static aka_uac_stats_t keep_stats(const aka_uac_usb_state_t *usb)
{
    aka_uac_stats_t stats = aka_uac_stream_stats(&memory->stream);
    stats.overflows += usb->ring_overflows;
    portENTER_CRITICAL(&lock);
    shared_stats = stats;
    portEXIT_CRITICAL(&lock);
    return stats;
}

static void watch_host(feeder_t *f, const aka_uac_usb_state_t *usb, uint32_t now)
{
    if (usb->connected != f->connected) {
        f->connected = usb->connected;
        f->lost_ms = now;
        if (usb->connected) {
            f->ramp_db = RAMP_DB;
            f->no_host_logged = false;
        }
    }
    if (!f->connected && !f->no_host_logged && now - f->lost_ms >= NO_HOST_MS) {
        f->no_host_logged = true;
        ESP_LOGI(TAG, "no host");
    }
}

static void report(feeder_t *f, const aka_uac_usb_state_t *usb, uint32_t now)
{
    const bool playing = memory->stream.phase != AKA_UAC_IDLE;
    const aka_uac_stats_t stats = keep_stats(usb);
    publish(usb, playing);
    const aka_uac_view_t view = {
        .connected = usb->connected,
        .format = usb->format,
        .mute = usb->mute,
        .volume = usb->volume,
        .max_volume = aka_dsp_volume(),
    };
    aka_uac_screen_update(&view);
    if (!playing) {
        f->stats_ms = now;
    } else if (now - f->stats_ms >= STATS_LOG_MS) {
        f->stats_ms = now;
        log_stats(stats);
    }
}

// ---------------- the task ----------------

static void step(feeder_t *f)
{
    const uint32_t now = now_ms();
    aka_uac_usb_state_t usb = aka_uac_usb_state();
    const bool silence = atomic_load(&silence_wanted);
    usb.format.on = usb.format.on && !silence;
    watch_host(f, &usb, now);
    if (!silence) { // the mode is ending: the DAC is the player's again
        apply_loudness(f, &usb, now);
    }
    const bool was_playing = memory->stream.phase != AKA_UAC_IDLE;
    aka_uac_stream_step(&memory->stream, &usb.format, now);
    aka_uac_usb_set_missing(aka_uac_stream_missing(&memory->stream));
    if (was_playing && memory->stream.phase == AKA_UAC_IDLE) {
        log_stats(keep_stats(&usb)); // the stream has ended
    }
    if (now - f->report_ms >= REPORT_MS) {
        f->report_ms = now;
        report(f, &usb, now);
    }
}

static void feeder_task(void *arg)
{
    (void)arg;
    feeder_t f = {.lost_ms = now_ms(), .dac_db = 1.0f, .ramp_db = RAMP_DB};
    bool told = false;
    while (!atomic_load(&quit_wanted)) {
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(IDLE_WAIT_MS));
        const bool silence = atomic_load(&silence_wanted);
        step(&f);
        if (silence && !told) {
            told = true;
            xSemaphoreGive(silenced);
        }
    }
    xSemaphoreGive(ended);
    vTaskDelete(NULL);
}

// ---------------- start and stop ----------------

static void release_memory(void)
{
    aka_session_unregister(session);
    session = NULL;
    heap_caps_free(memory);
    memory = NULL;
}

static esp_err_t take_memory(void)
{
    memory = heap_caps_calloc(1, sizeof(*memory), MALLOC_CAP_SPIRAM);
    if (memory == NULL) {
        return ESP_ERR_NO_MEM;
    }
    aka_uac_ring_init(&memory->ring, memory->ring_data, RING_BYTES);
    aka_uac_stream_init(&memory->stream, aka_uac_engine_port(), &memory->ring);
    const aka_session_ops_t no_keys = {0}; // the host has the controls
    esp_err_t err = aka_session_register(SOURCE, &no_keys, &session);
    if (err == ESP_OK) {
        const aka_uac_usb_state_t nothing = {0};
        publish(&nothing, false);
        err = aka_session_activate(session);
    }
    if (err != ESP_OK) {
        release_memory();
    }
    return err;
}

// Ends the task, which has closed its stream before.
static bool end_task(void)
{
    atomic_store(&quit_wanted, true);
    xTaskNotifyGive(task);
    if (xSemaphoreTake(ended, pdMS_TO_TICKS(END_WAIT_MS)) != pdTRUE) {
        return false;
    }
    task = NULL;
    return true;
}

static esp_err_t start_task(void)
{
    if (silenced == NULL) {
        silenced = xSemaphoreCreateBinaryStatic(&silenced_memory);
        ended = xSemaphoreCreateBinaryStatic(&ended_memory);
    }
    (void)xSemaphoreTake(silenced, 0);
    (void)xSemaphoreTake(ended, 0);
    atomic_store(&silence_wanted, false);
    atomic_store(&quit_wanted, false);
    portENTER_CRITICAL(&lock);
    shared_stats = (aka_uac_stats_t){0};
    portEXIT_CRITICAL(&lock);
    if (xTaskCreatePinnedToCore(feeder_task, "usb_feed", TASK_STACK_BYTES, NULL, TASK_PRIORITY,
                                &task, TASK_CORE) != pdPASS) {
        task = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

// Before any task: a mode that starts at boot may run before this component's
// module does.
__attribute__((constructor)) static void create_control(void)
{
    control = xSemaphoreCreateMutexStatic(&control_memory);
}

static esp_err_t start_locked(bool windows_feedback)
{
    if (memory != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = take_memory();
    if (err != ESP_OK) {
        return err;
    }
    err = start_task();
    if (err != ESP_OK) {
        release_memory();
        return err;
    }
    const aka_uac_usb_config_t usb = {
        .ring = &memory->ring, .feeder = task, .windows = windows_feedback};
    err = aka_uac_usb_start(&usb);
    if (err == ESP_ERR_TIMEOUT) {
        // TinyUSB may still run and write into the memory: it stays.
        atomic_store(&silence_wanted, true);
        (void)aka_session_activate(NULL);
    } else if (err != ESP_OK && end_task()) {
        release_memory();
    }
    return err;
}

static esp_err_t stop_locked(void)
{
    if (memory == NULL) {
        return ESP_OK;
    }
    if (task != NULL) {
        atomic_store(&silence_wanted, true); // first the sound ends
        xTaskNotifyGive(task);
        if (xSemaphoreTake(silenced, pdMS_TO_TICKS(SILENCE_WAIT_MS)) != pdTRUE) {
            ESP_LOGW(TAG, "uac stream not closed in time");
        }
    }
    const esp_err_t err = aka_uac_usb_stop();
    if (err != ESP_OK) {
        return err; // the interrupt may still use the memory
    }
    if (task != NULL && !end_task()) {
        return ESP_ERR_TIMEOUT;
    }
    release_memory();
    return ESP_OK;
}

esp_err_t aka_uac_feeder_start(bool windows_feedback)
{
    (void)xSemaphoreTake(control, portMAX_DELAY);
    const esp_err_t err = start_locked(windows_feedback);
    (void)xSemaphoreGive(control);
    return err;
}

esp_err_t aka_uac_feeder_stop(void)
{
    (void)xSemaphoreTake(control, portMAX_DELAY);
    const esp_err_t err = stop_locked();
    if (err != ESP_OK) {
        (void)aka_session_activate(NULL); // the keys are the player's again
    }
    (void)xSemaphoreGive(control);
    return err;
}

aka_uac_stats_t aka_uac_feeder_stats(void)
{
    portENTER_CRITICAL(&lock);
    const aka_uac_stats_t stats = shared_stats;
    portEXIT_CRITICAL(&lock);
    return stats;
}
