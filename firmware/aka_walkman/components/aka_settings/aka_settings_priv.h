// Parts of aka_settings that only this component and its tests use.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_queue.h"
#include "aka_settings.h"

#define AKA_SETTINGS_TAG "settings"

// ---------------- store (aka_settings_store.c) ----------------

// Stores a value without acting on it: for what has happened already.
esp_err_t aka_settings_record_int(const char *key, int32_t value);
esp_err_t aka_settings_record_str(const char *key, const char *value);
// The value, or `fallback` for a key that is not there.
int32_t aka_settings_int(const char *key, int32_t fallback);
// Forgets what was read, so that it is read again (host tests).
void aka_settings_store_reset(void);

// ---------------- built-in settings (aka_settings_builtin.c) ----------------

// Puts the saved audio and display settings into effect. What fails is tried
// again by aka_settings_builtin_observe().
void aka_settings_builtin_apply(void);
// Acts on a setting that was just stored. Settings of others are left alone.
void aka_settings_builtin_changed(const char *key);
// Whether a text may be set: empty, or one that can take effect.
bool aka_settings_builtin_accepts(const char *key, const char *value);
// Stores what was changed elsewhere (console, knob), and retries what failed.
void aka_settings_builtin_observe(void);
// Forgets what was seen (host tests).
void aka_settings_builtin_reset(void);

// ---------------- the track that plays (aka_settings_state.c) ----------------

// A file outside the queue was started; NULL: something that is no file, which
// cannot be resumed. Queue entries are read from the queue itself.
void aka_settings_file_started(const char *path);

// ---------------- saved playback (aka_settings_state.c) ----------------

// Restores queue, track and position, paused. Does nothing with `resume` off.
void aka_settings_resume(void);
// Every few hundred ms: saves while playing, on pause and on a new track.
void aka_settings_state_tick(uint32_t now_ms);
// Saves now, for the shutdown handler.
void aka_settings_state_save(void);
// No more saving, for a factory reset, and saving again after one that failed.
void aka_settings_state_stop(void);
void aka_settings_state_allow(void);
// Removes the saved queue file.
esp_err_t aka_settings_state_erase(void);
// Host tests: a fresh boot.
void aka_settings_state_reset(void);

// ---------------- queue file (aka_settings_queue.c) ----------------

#define AKA_SETTINGS_QUEUE_SAVED_MAX 200

// The first entry of the part of a queue of `length` entries that is saved,
// with `current` (-1: none) inside it.
size_t aka_settings_queue_window(size_t length, int current);
// A number that changes when what would be saved changes.
uint32_t aka_settings_queue_hash(size_t first);
esp_err_t aka_settings_queue_write(const char *dir, size_t first);
// Appends the saved entries to the queue. ESP_ERR_NOT_FOUND: no file.
esp_err_t aka_settings_queue_read(const char *dir);
esp_err_t aka_settings_queue_remove(const char *dir);
