// The board under the whole client, for test_session.c: an audio engine that
// "plays" in time and keeps what it was given, locks and a clock.
#include "fake_board.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "aka_audio.h"
#include "aka_dsd.h"
#include "lyrion_decode.h"

#define SPEED 2              // times real time
#define ENGINE_MS 1000       // the ring buffer of the fake engine
#define KEPT_FRAMES (44100 * 60)

static pthread_mutex_t engine = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t shared = PTHREAD_MUTEX_INITIALIZER;
static struct {
    bool open;
    bool paused;
    int rate;
    uint64_t written;
    uint64_t given; // frames "heard", since start
    uint64_t at_us;
} audio;

fake_board_t fake_board;

static uint64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000;
}

uint32_t lyrion_port_now_ms(void)
{
    return (uint32_t)(now_us() / 1000);
}
void lyrion_decode_port_lock(void)
{
    pthread_mutex_lock(&shared);
}
void lyrion_decode_port_unlock(void)
{
    pthread_mutex_unlock(&shared);
}
void lyrion_decode_port_sleep(uint32_t ms)
{
    usleep(ms * 1000);
}

// Lock held: what has been heard by now.
static void advance(void)
{
    const uint64_t now = now_us();
    if (audio.open && !audio.paused) {
        const uint64_t due = (now - audio.at_us) * (uint64_t)audio.rate * SPEED / 1000000;
        const uint64_t left = audio.written - audio.given;
        audio.given += due < left ? due : left;
    }
    audio.at_us = now;
}

esp_err_t aka_audio_open(int rate, int bits, int channels, uint32_t flags)
{
    (void)bits;
    (void)channels;
    (void)flags;
    pthread_mutex_lock(&engine);
    audio.open = true;
    audio.paused = false;
    audio.rate = rate;
    audio.written = audio.given;
    audio.at_us = now_us();
    fake_board.opens++;
    pthread_mutex_unlock(&engine);
    return ESP_OK;
}

esp_err_t aka_audio_write(const int32_t *frames, size_t n, uint32_t timeout_ms)
{
    pthread_mutex_lock(&engine);
    advance();
    const uint64_t room = (uint64_t)audio.rate * ENGINE_MS / 1000;
    const bool fits = audio.written - audio.given + n <= room;
    if (fits && fake_board.frames + n <= KEPT_FRAMES) {
        memcpy(fake_board.kept + 2 * fake_board.frames, frames, n * 2 * sizeof(int32_t));
        fake_board.frames += n;
        audio.written += n;
    }
    pthread_mutex_unlock(&engine);
    if (!fits) {
        usleep((timeout_ms < 10 ? timeout_ms : 10) * 1000);
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

esp_err_t aka_audio_flush(void)
{
    pthread_mutex_lock(&engine);
    advance();
    audio.written = audio.given;
    fake_board.flushes++;
    pthread_mutex_unlock(&engine);
    return ESP_OK;
}

esp_err_t aka_audio_close(void)
{
    pthread_mutex_lock(&engine);
    audio.given = audio.paused ? audio.given : audio.written; // plays the rest
    audio.open = false;
    pthread_mutex_unlock(&engine);
    return ESP_OK;
}

esp_err_t aka_audio_pause(bool pause)
{
    pthread_mutex_lock(&engine);
    advance();
    audio.paused = pause;
    pthread_mutex_unlock(&engine);
    return ESP_OK;
}

bool aka_audio_is_open(void)
{
    return audio.open;
}

esp_err_t aka_audio_stats(aka_audio_stats_t *stats)
{
    pthread_mutex_lock(&engine);
    advance();
    stats->frames_out = audio.given;
    stats->underruns = 0;
    stats->buffered_ms =
        audio.rate > 0 ? (uint32_t)((audio.written - audio.given) * 1000 / (uint64_t)audio.rate)
                       : 0;
    pthread_mutex_unlock(&engine);
    return ESP_OK;
}

esp_err_t aka_dsd_output_release(void)
{
    return ESP_OK;
}

void fake_board_reset(void)
{
    static int32_t kept[2 * KEPT_FRAMES];
    memset(&fake_board, 0, sizeof(fake_board));
    memset(&audio, 0, sizeof(audio));
    fake_board.kept = kept;
    fake_board.volume = 30;
}
