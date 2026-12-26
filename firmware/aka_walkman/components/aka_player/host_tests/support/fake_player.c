// The audio engine as the player sees it, without output, and a player port
// without tasks: commands run in the caller.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_player.h"
#include "esp_log.h"
#include "fake_player.h"
#include "host_log.h"

#define DEFAULT_CAPACITY (512 * 1024)
#define TICK_MS 5

fake_audio_t fake_audio = {.capacity = DEFAULT_CAPACITY};
fake_event_t fake_events[FAKE_EVENTS_MAX];
size_t fake_event_count;

static uint32_t now_ms;
static uint32_t random_state = 1;

// ---------------- audio engine ----------------

esp_err_t aka_audio_open(int rate, int bits, int channels, uint32_t flags)
{
    (void)flags;
    const bool supported = rate == 44100 || rate == 48000 || rate == 96000 || rate == 192000;
    if (!supported || channels != AKA_AUDIO_CHANNELS) {
        return ESP_ERR_INVALID_ARG;
    }
    fake_audio.rate = rate;
    fake_audio.bits = bits;
    fake_audio.open = true;
    fake_audio.paused = false;
    fake_audio.opens++;
    return ESP_OK;
}

esp_err_t aka_audio_write(const int32_t *frames, size_t n, uint32_t timeout_ms)
{
    (void)timeout_ms;
    if (!fake_audio.open) {
        return ESP_ERR_INVALID_STATE;
    }
    if (fake_audio.buffered + n > fake_audio.capacity) {
        return ESP_ERR_TIMEOUT;
    }
    for (size_t i = 0; i < n && fake_audio.written + i < FAKE_CAPTURE_FRAMES; i++) {
        memcpy(&fake_audio.capture[(fake_audio.written + i) * 2], &frames[i * 2],
               2 * sizeof(*frames));
    }
    fake_audio.buffered += n;
    fake_audio.written += n;
    return fake_audio.start_fails ? ESP_ERR_TIMEOUT : ESP_OK;
}

esp_err_t aka_audio_flush(void)
{
    fake_audio.flushes++;
    fake_audio.buffered = 0;
    return fake_audio.open ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t aka_audio_close(void)
{
    if (fake_audio.open) {
        fake_audio.closes++;
        if (!fake_audio.paused) {
            fake_audio.frames_out += fake_audio.buffered;
            now_ms += fake_audio.rate > 0
                          ? (uint32_t)(fake_audio.buffered * 1000 / (size_t)fake_audio.rate)
                          : 0;
            now_ms += fake_audio.stop_ms;
        }
    }
    fake_audio.buffered = 0;
    fake_audio.open = false;
    fake_audio.paused = false;
    return ESP_OK;
}

esp_err_t aka_audio_pause(bool pause)
{
    if (!fake_audio.open) {
        return ESP_ERR_INVALID_STATE;
    }
    fake_audio.paused = pause;
    return ESP_OK;
}

esp_err_t aka_audio_stats(aka_audio_stats_t *stats)
{
    *stats = (aka_audio_stats_t){
        .frames_out = fake_audio.frames_out,
        .underruns = fake_audio.underruns,
        .buffered_ms = fake_audio.rate > 0
                           ? (uint32_t)(fake_audio.buffered * 1000 / (size_t)fake_audio.rate)
                           : 0,
    };
    return ESP_OK;
}

bool aka_audio_is_open(void)
{
    return fake_audio.open;
}

// ---------------- player port ----------------

void aka_player_port_lock(aka_player_lock_t lock)
{
    (void)lock;
}

void aka_player_port_unlock(aka_player_lock_t lock)
{
    (void)lock;
}

void *aka_player_port_alloc(size_t bytes)
{
    return malloc(bytes);
}

void aka_player_port_free(void *memory)
{
    free(memory);
}

uint32_t aka_player_port_now_ms(void)
{
    return now_ms;
}

uint32_t aka_player_port_random(void)
{
    random_state = random_state * 1103515245u + 12345u;
    return random_state >> 8;
}

void aka_player_port_post(aka_event_id_t id, const void *payload, size_t size)
{
    (void)size;
    if (fake_event_count >= FAKE_EVENTS_MAX) {
        return;
    }
    fake_event_t *event = &fake_events[fake_event_count++];
    *event = (fake_event_t){.id = id, .queue_index = -1};
    if (id == AKA_EVENT_SESSION_CHANGED) {
        const aka_event_session_t *session = payload;
        snprintf(event->source, sizeof(event->source), "%s", session->source);
    } else {
        const aka_event_play_t *play = payload;
        event->queue_index = play->queue_index;
    }
}

esp_err_t aka_player_port_call(const aka_player_cmd_t *command)
{
    return aka_player_engine_handle(command);
}

// ---------------- helpers ----------------

void fake_reset(void)
{
    aka_player_engine_init();
    aka_player_set_transform(NULL, NULL);
    aka_player_set_gapless(true);
    aka_player_set_volume_handler(NULL, NULL);
    aka_player_stop();
    aka_player_queue_reset();
    aka_player_session_reset();
    fake_audio = (fake_audio_t){.capacity = DEFAULT_CAPACITY};
    fake_event_count = 0;
    aka_host_log_reset();
}

// The output takes what `ms` of its rate are.
static void hear(uint32_t ms)
{
    if (!fake_audio.open || fake_audio.paused) {
        return;
    }
    size_t n = (size_t)fake_audio.rate * ms / 1000;
    n = n < fake_audio.buffered ? n : fake_audio.buffered;
    fake_audio.buffered -= n;
    fake_audio.frames_out += n;
}

uint32_t fake_run(uint32_t max_ms)
{
    const uint32_t start = now_ms;
    while (now_ms - start < max_ms) {
        if (aka_player_engine_step(now_ms) == AKA_PLAYER_IDLE) {
            break;
        }
        now_ms += TICK_MS;
        hear(TICK_MS);
    }
    return now_ms - start;
}

size_t fake_events_of(aka_event_id_t id)
{
    size_t count = 0;
    for (size_t i = 0; i < fake_event_count; i++) {
        count += fake_events[i].id == id;
    }
    return count;
}

static void put_le(FILE *file, uint32_t value, int bytes)
{
    for (int i = 0; i < bytes; i++) {
        fputc((int)(value >> (8 * i) & 0xff), file);
    }
}

const char *fake_wav(const char *name, int channels, uint32_t rate, uint32_t frames)
{
    static char paths[16][64];
    static size_t next;
    char *path = paths[next++ % 16];
    snprintf(path, sizeof(paths[0]), "player_%s", name);
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        abort();
    }
    const uint32_t data = frames * (uint32_t)channels * 2;
    fputs("RIFF", file);
    put_le(file, 36 + data, 4);
    fputs("WAVEfmt ", file);
    put_le(file, 16, 4);
    put_le(file, 1, 2);
    put_le(file, (uint32_t)channels, 2);
    put_le(file, rate, 4);
    put_le(file, rate * (uint32_t)channels * 2, 4);
    put_le(file, (uint32_t)channels * 2, 2);
    put_le(file, 16, 2);
    fputs("data", file);
    put_le(file, data, 4);
    for (uint32_t i = 0; i < frames; i++) {
        for (int c = 0; c < channels; c++) {
            put_le(file, (c == 0 ? i : 0u - i) & 0xffff, 2);
        }
    }
    fclose(file);
    return path;
}
