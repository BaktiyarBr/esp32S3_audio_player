#include <stdatomic.h>
#include <stdlib.h>

#include "aka_audio.h"
#include "aka_player.h"
#include "aka_sp_net.h"
#include "aka_sp_player.h"
#include "aka_wifi.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TAG "spotify"
#define FETCH_STACK_BYTES (10 * 1024) // TLS
#define FETCH_PRIORITY 3
#define FETCH_CORE 0
#define FETCH_IDLE_MS 100
#define READY_MS 8000
#define RATE_HZ 44100 // of every Spotify file
#define END_SLACK_MS 10000 // what may still be buffered at the end

typedef struct {
    aka_sp_audio_t *audio;
    aka_sp_range_t *range;
    uint32_t generation;
    uint32_t duration_ms;
    StaticSemaphore_t lock_memory;
    SemaphoreHandle_t lock;
} track_t;

static aka_sp_player_event_fn event_out;
static atomic_uint generation; // of the track that counts
static atomic_uint fetchers;   // tasks that are still there
static atomic_bool ours;       // the player has our source
static uint32_t base_ms;
static uint64_t base_out;
static uint32_t duration_ms;

static uint64_t frames_out(void)
{
    aka_audio_stats_t stats;
    return aka_audio_stats(&stats) == ESP_OK ? stats.frames_out : 0;
}

// ---------------- what aka_sp_audio.h asks for ----------------

static esp_err_t fetch(void *ctx, uint64_t offset, uint8_t *out, size_t len, size_t *got,
                       uint64_t *total)
{
    track_t *track = ctx;
    return aka_sp_range_get(track->range, offset, out, len, got, total);
}

static void pause_ms(void *ctx, uint32_t ms)
{
    (void)ctx;
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static uint32_t now_ms(void *ctx)
{
    (void)ctx;
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static bool quitting(void *ctx)
{
    (void)ctx;
    return aka_sp_net_quitting();
}

static void lock(void *ctx)
{
    xSemaphoreTake(((track_t *)ctx)->lock, portMAX_DELAY);
}

static void unlock(void *ctx)
{
    xSemaphoreGive(((track_t *)ctx)->lock);
}

static uint32_t position_now(void)
{
    const uint64_t out = frames_out();
    const uint64_t heard = out > base_out ? out - base_out : 0;
    const uint64_t ms = base_ms + heard * 1000 / RATE_HZ;
    return duration_ms > 0 && ms > duration_ms ? duration_ms : (uint32_t)ms;
}

// In the player task.
static void closed(void *ctx, bool ended, bool starved)
{
    const track_t *track = ctx;
    if (track->generation != atomic_load(&generation)) {
        return; // stopped by us
    }
    if (atomic_exchange(&ours, false)) {
        aka_wifi_streaming(false);
    }
    const bool at_end =
        ended && (track->duration_ms == 0 || position_now() + END_SLACK_MS >= track->duration_ms);
    event_out(starved  ? AKA_SP_EVENT_STARVED
              : at_end ? AKA_SP_EVENT_ENDED
                       : AKA_SP_EVENT_TAKEN,
              track->generation);
}

static void freed(void *ctx)
{
    track_t *track = ctx;
    vSemaphoreDelete(track->lock);
    free(track);
}

static void fetch_task(void *arg)
{
    track_t *track = arg;
    while (!aka_sp_audio_stopped(track->audio)) {
        if (!aka_sp_audio_step(track->audio)) {
            vTaskDelay(pdMS_TO_TICKS(FETCH_IDLE_MS));
        }
    }
    aka_sp_range_close(track->range);
    track->range = NULL;
    ESP_LOGD(TAG, "fetch stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    aka_sp_audio_release(track->audio); // may free `track`
    atomic_fetch_sub(&fetchers, 1);
    vTaskDeleteWithCaps(NULL);
}

// A new track with its fetch task running; NULL without memory.
static track_t *track_new(const char *url, const uint8_t key[AKA_SP_KEY_BYTES])
{
    track_t *track = calloc(1, sizeof(*track));
    if (track == NULL) {
        return NULL;
    }
    track->lock = xSemaphoreCreateMutexStatic(&track->lock_memory);
    track->range = aka_sp_range_open(url);
    const aka_sp_audio_io_t io = {.fetch = fetch,
                                  .wait = pause_ms,
                                  .now_ms = now_ms,
                                  .quit = quitting,
                                  .lock = lock,
                                  .unlock = unlock,
                                  .closed = closed,
                                  .freed = freed,
                                  .ctx = track};
    track->audio = track->range != NULL ? aka_sp_audio_new(&io, key) : NULL;
    if (track->audio == NULL) {
        aka_sp_range_close(track->range);
        freed(track);
        return NULL;
    }
    atomic_fetch_add(&fetchers, 1);
    if (xTaskCreatePinnedToCoreWithCaps(fetch_task, "sp_fetch", FETCH_STACK_BYTES, track,
                                        FETCH_PRIORITY, NULL, FETCH_CORE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        != pdPASS) {
        atomic_fetch_sub(&fetchers, 1);
        aka_sp_range_close(track->range);
        aka_sp_audio_t *audio = track->audio;
        aka_sp_audio_release(audio); // the fetcher's
        aka_sp_audio_release(audio); // the source's; frees
        return NULL;
    }
    return track;
}

// Gives up the source that the player never got.
static void abandon(track_t *track)
{
    aka_src_t *src = aka_sp_audio_src(track->audio);
    atomic_fetch_add(&generation, 1); // its close() is not an event
    src->close(src);
}

// ---------------- what the core asks for ----------------

void aka_sp_player_start(aka_sp_player_event_fn event)
{
    event_out = event;
    atomic_store(&ours, false);
}

void aka_sp_player_stop(void *ctx)
{
    (void)ctx;
    atomic_fetch_add(&generation, 1);
    if (!atomic_exchange(&ours, false)) {
        return; // the player is someone else's by now
    }
    const esp_err_t err = aka_player_stop();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "stop rc=%s", esp_err_to_name(err));
    }
    aka_wifi_streaming(false);
}

aka_sp_play_result_t aka_sp_player_play(void *ctx, const char *url,
                                        const uint8_t key[AKA_SP_KEY_BYTES],
                                        const aka_session_info_t *info, uint32_t position_ms,
                                        aka_sp_may_start_fn may_start, void *arg)
{
    aka_sp_player_stop(ctx);
    track_t *track = track_new(url, key);
    if (track == NULL) {
        ESP_LOGW(TAG, "no memory to play");
        return AKA_SP_PLAY_FAILED;
    }
    track->duration_ms = info->duration_ms;
    const esp_err_t ready = aka_sp_audio_ready(track->audio, READY_MS);
    if (ready != ESP_OK) {
        abandon(track);
        return ready == ESP_ERR_INVALID_RESPONSE ? AKA_SP_PLAY_REFUSED : AKA_SP_PLAY_FAILED;
    }
    if (!may_start(arg)) {
        abandon(track);
        return AKA_SP_PLAY_TAKEN;
    }
    track->generation = atomic_load(&generation);
    base_ms = 0;
    base_out = frames_out();
    duration_ms = info->duration_ms;
    // The player closes the source itself if it cannot play it.
    atomic_store(&ours, true);
    aka_wifi_streaming(true);
    esp_err_t err = aka_player_play_src(aka_sp_audio_src(track->audio), "ogg", info);
    // A pick made while the player opened the track is ahead of anything sent to
    // it now: the seek below would move the user's file.
    if (err == ESP_OK && !may_start(arg)) {
        if (atomic_exchange(&ours, false)) {
            aka_wifi_streaming(false);
        }
        return AKA_SP_PLAY_TAKEN;
    }
    if (err == ESP_OK && position_ms > 0) {
        base_out = frames_out();
        base_ms = position_ms;
        err = aka_player_seek(position_ms);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "play rc=%s", esp_err_to_name(err));
        aka_sp_player_stop(ctx);
        return AKA_SP_PLAY_FAILED;
    }
    return AKA_SP_PLAY_OK;
}

bool aka_sp_player_pause(void *ctx, bool pause)
{
    (void)ctx;
    return atomic_load(&ours) && (pause ? aka_player_pause() : aka_player_resume()) == ESP_OK;
}

bool aka_sp_player_toggle(void)
{
    return atomic_load(&ours) && aka_player_toggle() == ESP_OK;
}

bool aka_sp_player_seek(void *ctx, uint32_t ms)
{
    (void)ctx;
    if (!atomic_load(&ours) || (duration_ms > 0 && ms >= duration_ms)) {
        return false;
    }
    if (aka_player_seek(ms) != ESP_OK) {
        return false;
    }
    base_out = frames_out();
    base_ms = ms;
    return true;
}

uint32_t aka_sp_player_position_ms(void *ctx)
{
    (void)ctx;
    return position_now();
}

bool aka_sp_player_current(uint32_t of)
{
    return of == atomic_load(&generation);
}

bool aka_sp_player_end(uint32_t wait_ms)
{
    aka_sp_player_stop(NULL);
    for (uint32_t waited = 0; atomic_load(&fetchers) > 0 && waited < wait_ms; waited += 50) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return atomic_load(&fetchers) == 0;
}
