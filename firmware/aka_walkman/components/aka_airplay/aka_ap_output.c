// See aka_ap_output.h. The control task and the playback task share only the
// atomics below.
#include <stdatomic.h>

#include "aka_ap_output.h"
#include "aka_ap_resample.h"
#include "aka_audio.h"
#include "audio_output.h"
#include "audio_receiver.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TAG "airplay"

#define SOURCE_RATE 44100
#define HIGH_RATE 48000
#define BLOCK_FRAMES AKA_AP_RESAMPLE_IN_MAX
// What is kept in the engine's ring: more than the 100 ms it starts at.
#define TARGET_MS 150
// The I2S DMA behind it: 8 buffers of 480 frames (aka_audio_port.h).
#define DMA_MS 87
#define LATENCY_US ((TARGET_MS + DMA_MS) * 1000)
#define WRITE_TIMEOUT_MS 200
#define STACK_BYTES 6144
#define IDLE_MS 10
#define AWAY_MS 20
#define FULL_MS 5
#define YIELD_WAIT_MS 10
#define YIELD_TRIES 100 // a write may block for WRITE_TIMEOUT_MS

// audio_receiver.c: patched in.
void audio_receiver_get_playout(uint32_t *conceals, uint32_t *buffered_ms);

typedef struct {
    int16_t in[BLOCK_FRAMES * 2];
    int32_t out[AKA_AP_RESAMPLE_OUT_MAX * 2];
} blocks_t;

static struct {
    atomic_bool quit;
    atomic_bool session;
    atomic_uint holds;
    atomic_bool set_48k;
    atomic_bool flush;      // drop what the engine holds
    atomic_int source_rate;
    atomic_bool running;    // the playback task lives
    atomic_bool released;   // it has seen AKA_AP_HOLD_LOCAL and holds nothing
    atomic_uint underruns;  // of this or the last stream
    atomic_uint buffer_ms;
    atomic_uint peak;       // since it was last taken
    SemaphoreHandle_t done;
    TaskHandle_t task;
} shared = {.source_rate = SOURCE_RATE};

// The playback task's own.
typedef struct {
    int rate; // of the engine; 0 while this task has nothing open
    bool flushed;
    aka_ap_resample_t *resample;
    bool counting; // the bases below are of the present stream
    uint32_t engine_base;
    uint32_t conceal_seen;
    bool in_hole;
    uint32_t holes;
} player_t;

static int engine_rate(void)
{
    const int source = atomic_load(&shared.source_rate);
    if (source == HIGH_RATE) {
        return HIGH_RATE;
    }
    return atomic_load(&shared.set_48k) ? HIGH_RATE : SOURCE_RATE;
}

static uint32_t engine_underruns(uint32_t *buffered_ms)
{
    aka_audio_stats_t stats = {0};
    (void)aka_audio_stats(&stats);
    if (buffered_ms != NULL) {
        *buffered_ms = stats.buffered_ms;
    }
    return stats.underruns;
}

// `rendered`: the receiver was just read, so holes can be told apart.
static void count(player_t *player, bool rendered)
{
    uint32_t conceals = 0;
    uint32_t stored_ms = 0;
    uint32_t engine_ms = 0;
    audio_receiver_get_playout(&conceals, &stored_ms);
    const uint32_t dry = engine_underruns(&engine_ms);
    if (!player->counting) {
        player->counting = true;
        player->engine_base = dry;
        player->conceal_seen = conceals;
        player->in_hole = false;
        player->holes = 0;
    }
    // A hole lasts many blocks; it counts once.
    if (rendered) {
        const bool hole = conceals != player->conceal_seen;
        player->holes += hole && !player->in_hole ? 1u : 0u;
        player->in_hole = hole;
        player->conceal_seen = conceals;
    }
    atomic_store(&shared.underruns, player->holes + (dry - player->engine_base));
    atomic_store(&shared.buffer_ms, stored_ms + engine_ms);
}

static void drop(player_t *player)
{
    if (player->rate != 0 && !player->flushed) {
        (void)aka_audio_flush(); // fades out
        player->flushed = true;
        if (player->resample != NULL) {
            aka_ap_resample_reset(player->resample);
        }
    }
}

static void close_engine(player_t *player)
{
    if (player->rate != 0) {
        drop(player);
        (void)aka_audio_close();
        player->rate = 0;
    }
}

static bool ready_engine(player_t *player, int rate)
{
    if (player->rate == rate && aka_audio_is_open()) {
        return true;
    }
    const esp_err_t err = aka_audio_open(rate, 16, AKA_AUDIO_CHANNELS, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "output rate=%d rc=%s", rate, esp_err_to_name(err));
        return false;
    }
    player->rate = rate;
    ESP_LOGI(TAG, "stream start rate=%d", rate);
    return true;
}

// The block as frames of the engine's format; returns how many are in blocks->out.
static size_t convert(player_t *player, blocks_t *blocks, size_t n, int rate)
{
    const int source = atomic_load(&shared.source_rate);
    if (rate == HIGH_RATE && source != HIGH_RATE) {
        if (player->resample == NULL && aka_ap_resample_create(&player->resample) != ESP_OK) {
            atomic_store(&shared.set_48k, false);
            ESP_LOGE(TAG, "no memory for the resampler, staying at 44.1 kHz");
            return 0;
        }
        return aka_ap_resample_run(player->resample, blocks->in, n, blocks->out);
    }
    for (size_t i = 0; i < n * 2; i++) {
        blocks->out[i] = (int32_t)((uint32_t)(uint16_t)blocks->in[i] << 16);
    }
    return n;
}

// Remembers the loudest sample written, on a 16-bit scale. The control task takes
// and clears it meanwhile, so the old figure is only raised, never written back.
static void note_peak(const int32_t *frames, size_t count)
{
    uint32_t top = 0;
    for (size_t i = 0; i < count * 2; i++) {
        const int32_t sample = frames[i] >> 16;
        const uint32_t level = (uint32_t)(sample < 0 ? -sample : sample);
        top = level > top ? level : top;
    }
    unsigned seen = atomic_load(&shared.peak);
    while (top > seen && !atomic_compare_exchange_weak(&shared.peak, &seen, top)) {
    }
}

// One turn; returns how long to sleep after it.
static uint32_t turn(player_t *player, blocks_t *blocks)
{
    const unsigned holds = atomic_load(&shared.holds);
    if ((holds & AKA_AP_HOLD_LOCAL) != 0) {
        close_engine(player); // for the local player, which waits for this
        atomic_store(&shared.released, true);
        return AWAY_MS;
    }
    if (!atomic_load(&shared.session)) {
        close_engine(player);
        player->counting = false;
        return AWAY_MS;
    }
    if (atomic_exchange(&shared.flush, false)) {
        drop(player);
    }
    if (holds != 0 || !audio_receiver_is_playing()) {
        drop(player);
        return IDLE_MS;
    }
    uint32_t engine_ms = 0;
    (void)engine_underruns(&engine_ms);
    if (player->rate != 0 && engine_ms >= TARGET_MS) {
        count(player, false);
        return FULL_MS;
    }
    const size_t n = audio_receiver_read(blocks->in, BLOCK_FRAMES);
    const int rate = engine_rate();
    if (n == 0 || !ready_engine(player, rate)) {
        return FULL_MS;
    }
    const size_t frames = convert(player, blocks, n, rate);
    if (frames > 0) {
        const esp_err_t err = aka_audio_write(blocks->out, frames, WRITE_TIMEOUT_MS);
        player->flushed = false;
        if (err == ESP_ERR_INVALID_STATE) {
            player->rate = 0; // closed by someone else
        } else if (err != ESP_OK) {
            ESP_LOGW(TAG, "write rc=%s", esp_err_to_name(err));
            return IDLE_MS;
        } else {
            note_peak(blocks->out, frames);
        }
    }
    count(player, true);
    return 0;
}

static void output_task(void *arg)
{
    blocks_t *blocks = arg;
    player_t player = {0};
    while (!atomic_load(&shared.quit)) {
        const uint32_t sleep_ms = turn(&player, blocks);
        if (sleep_ms > 0) {
            vTaskDelay(pdMS_TO_TICKS(sleep_ms));
        }
    }
    close_engine(&player);
    atomic_store(&shared.running, false);
    aka_ap_resample_destroy(player.resample);
    heap_caps_free(blocks);
    xSemaphoreGive(shared.done);
    vTaskSuspend(NULL); // aka_ap_output_stop() deletes it
}

esp_err_t aka_ap_output_start(void)
{
    atomic_store(&shared.quit, false);
    atomic_store(&shared.session, false);
    atomic_store(&shared.holds, 0u);
    atomic_store(&shared.flush, false);
    atomic_store(&shared.source_rate, SOURCE_RATE);
    atomic_store(&shared.underruns, 0u);
    atomic_store(&shared.buffer_ms, 0u);
    atomic_store(&shared.peak, 0u);
    atomic_store(&shared.running, true);
    shared.done = xSemaphoreCreateBinary();
    blocks_t *blocks = heap_caps_malloc_prefer(sizeof(*blocks), 2, MALLOC_CAP_SPIRAM,
                                               MALLOC_CAP_DEFAULT);
    if (shared.done != NULL && blocks != NULL
        && xTaskCreateWithCaps(output_task, "ap_out", STACK_BYTES, blocks,
                               AUDIO_PLAYBACK_TASK_PRIORITY, &shared.task,
                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
               == pdPASS) {
        return ESP_OK;
    }
    atomic_store(&shared.running, false);
    heap_caps_free(blocks);
    if (shared.done != NULL) {
        vSemaphoreDelete(shared.done);
        shared.done = NULL;
    }
    return ESP_ERR_NO_MEM;
}

void aka_ap_output_stop(void)
{
    if (shared.done == NULL) {
        return;
    }
    atomic_store(&shared.quit, true);
    xSemaphoreTake(shared.done, portMAX_DELAY);
    vTaskDeleteWithCaps(shared.task);
    vSemaphoreDelete(shared.done);
    shared.done = NULL;
    shared.task = NULL;
}

bool aka_ap_output_yield(void)
{
    if (!atomic_load(&shared.running)) {
        return false;
    }
    // Before the hold, so that only a turn that saw it can answer.
    atomic_store(&shared.released, false);
    const unsigned before = atomic_fetch_or(&shared.holds, AKA_AP_HOLD_LOCAL);
    for (int i = 0;
         i < YIELD_TRIES && atomic_load(&shared.running) && !atomic_load(&shared.released); i++) {
        vTaskDelay(pdMS_TO_TICKS(YIELD_WAIT_MS));
    }
    return (before & AKA_AP_HOLD_LOCAL) == 0;
}

void aka_ap_output_session(bool active)
{
    atomic_store(&shared.session, active);
}

void aka_ap_output_hold(unsigned reason, bool on)
{
    if (on) {
        atomic_fetch_or(&shared.holds, reason);
    } else {
        atomic_fetch_and(&shared.holds, ~reason);
    }
}

unsigned aka_ap_output_holds(void)
{
    return atomic_load(&shared.holds);
}

void aka_ap_output_set_48k(bool on)
{
    atomic_store(&shared.set_48k, on);
}

void aka_ap_output_stats(uint32_t *underruns, uint32_t *buffer_ms)
{
    *underruns = atomic_load(&shared.underruns);
    *buffer_ms = atomic_load(&shared.buffer_ms);
}

uint32_t aka_ap_output_take_peak(void)
{
    return atomic_exchange(&shared.peak, 0u);
}

// ---------------- upstream's audio_output.h ----------------

void audio_output_flush(void)
{
    atomic_store(&shared.flush, true);
}

void audio_output_set_source_rate(int rate)
{
    atomic_store(&shared.source_rate, rate == HIGH_RATE ? HIGH_RATE : SOURCE_RATE);
}

uint32_t audio_output_get_hardware_latency_us(void)
{
    return LATENCY_US;
}

int64_t audio_output_get_next_playout_time_ns(int64_t now_us)
{
    return (now_us + LATENCY_US) * 1000;
}

bool audio_output_get_pipeline_us(int64_t *now_us, uint32_t *pipeline_us)
{
    uint32_t engine_ms = 0;
    (void)engine_underruns(&engine_ms);
    if (engine_ms == 0) {
        return false;
    }
    *now_us = esp_timer_get_time();
    *pipeline_us = (engine_ms + DMA_MS) * 1000u;
    return true;
}
