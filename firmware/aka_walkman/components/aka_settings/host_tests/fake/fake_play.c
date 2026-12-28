// The player, the session and the audio sink, on the real play queue.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_audio.h"
#include "aka_player.h"
#include "aka_player_port.h"
#include "aka_settings_port.h"
#include "aka_settings_priv.h"
#include "fake_settings.h"

fake_play_t fake_play;

static const aka_audio_sink_t dropping;

void fake_play_reset(void)
{
    aka_player_queue_reset();
    memset(&fake_play, 0, sizeof(fake_play));
    strcpy(fake_play.session.source, "local");
    fake_play.duration_ms = 100000;
}

// ---------------- what aka_queue.c needs ----------------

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
uint32_t aka_player_port_random(void)
{
    return 1234;
}
uint32_t aka_settings_port_random(void)
{
    return 4321;
}

// ---------------- player ----------------

static void start(const char *path)
{
    snprintf(fake_play.loaded, sizeof(fake_play.loaded), "%s", path);
    fake_play.session.position_ms = 0;
    fake_play.session.duration_ms = fake_play.duration_ms;
    if (fake_play.session.state == AKA_SESSION_STOPPED) {
        fake_play.session.state = AKA_SESSION_PLAYING;
    }
    fake_play.heard = fake_play.heard
                      || (!fake_play.silent && fake_play.session.state == AKA_SESSION_PLAYING);
}

// As the engine does, and the wrapper around it on the board.
esp_err_t aka_player_play(const char *path)
{
    aka_player_queue_leave();
    if (fake_play.play_error != ESP_OK) {
        fake_play.session.state = AKA_SESSION_STOPPED;
        aka_settings_file_started(NULL);
        return fake_play.play_error;
    }
    fake_play.session.state = AKA_SESSION_STOPPED;
    start(path);
    aka_settings_file_started(path);
    return ESP_OK;
}

esp_err_t aka_player_play_queue(void)
{
    aka_queue_entry_t entry;
    if (!aka_player_queue_first(&entry)) {
        return ESP_ERR_NOT_FOUND;
    }
    if (fake_play.session.state == AKA_SESSION_PAUSED) {
        fake_play.session.state = AKA_SESSION_PLAYING;
    }
    start(entry.path);
    return fake_play.play_error;
}

esp_err_t aka_player_next(void)
{
    aka_queue_entry_t entry;
    if (!aka_player_queue_next(false, &entry)) {
        return ESP_ERR_NOT_FOUND;
    }
    start(entry.path);
    return fake_play.play_error;
}

esp_err_t aka_player_pause(void)
{
    fake_play.session.state = AKA_SESSION_PAUSED;
    return ESP_OK;
}

esp_err_t aka_player_stop(void)
{
    fake_play.session.state = AKA_SESSION_STOPPED;
    return ESP_OK;
}

esp_err_t aka_player_seek(uint32_t ms)
{
    fake_play.seeks++;
    fake_play.session.position_ms = ms;
    return ESP_OK;
}

esp_err_t aka_session_info(aka_session_info_t *out)
{
    *out = fake_play.session;
    return ESP_OK;
}

// ---------------- audio ----------------

const aka_audio_sink_t *aka_settings_port_silent_sink(void)
{
    return &dropping;
}

esp_err_t aka_audio_set_sink(const aka_audio_sink_t *sink)
{
    fake_play.silent = sink == &dropping;
    return ESP_OK;
}
