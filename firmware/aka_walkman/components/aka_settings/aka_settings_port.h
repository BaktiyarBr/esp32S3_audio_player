// What aka_settings needs from the system: aka_settings_nvs.c and
// aka_settings_idf.c on the board, a fake in the host tests.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_audio.h"
#include "esp_err.h"

typedef enum {
    AKA_SETTINGS_LOCK_STORE,   // the values; held for a flash write at most
    AKA_SETTINGS_LOCK_CONTROL, // a change and what follows from it
    AKA_SETTINGS_LOCK_STATE,   // what is saved of the playback
    AKA_SETTINGS_LOCK_PLAYING, // the track that was last started; held briefly
    AKA_SETTINGS_LOCK_COUNT,
} aka_settings_lock_t;

void aka_settings_port_lock(aka_settings_lock_t lock);
void aka_settings_port_unlock(aka_settings_lock_t lock);

// NVS, one namespace. Opening again does nothing. ESP_ERR_NOT_FOUND: no such
// key. A write is committed before it returns.
esp_err_t aka_settings_port_open(void);
esp_err_t aka_settings_port_read_int(const char *key, int32_t *out);
esp_err_t aka_settings_port_read_str(const char *key, char *out, size_t size);
esp_err_t aka_settings_port_write_int(const char *key, int32_t value);
esp_err_t aka_settings_port_write_str(const char *key, const char *value);
esp_err_t aka_settings_port_erase_all(void);

// Posts AKA_EVENT_SETTING_CHANGED.
void aka_settings_port_changed(const char *key);

uint32_t aka_settings_port_random(void);
// An audio output that takes the frames slowly and drops them: for a track that
// is to be loaded paused without a sound.
const aka_audio_sink_t *aka_settings_port_silent_sink(void);
// The folder of queue.txt, and whether the card it is on can be used.
const char *aka_settings_port_queue_dir(void);
bool aka_settings_port_card_ready(void);
// Restarts, after a factory reset with `reset_first`, in a task of its own.
// `failed` (NULL allowed) is called there if the reset does not work.
esp_err_t aka_settings_port_reboot(bool reset_first, void (*failed)(void));
