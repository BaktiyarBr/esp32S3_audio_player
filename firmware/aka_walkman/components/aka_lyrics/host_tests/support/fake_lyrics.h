// What aka_lyrics needs from the rest of the firmware, faked.
#pragma once

#include <stdint.h>

#include "aka_lyrics_priv.h"
#include "aka_player.h"
#include "esp_heap_caps.h"

typedef struct {
    char path[AKA_QUEUE_PATH_MAX]; // "": the player says nothing plays
    aka_session_info_t session;
    int queue_current;
    aka_queue_entry_t queue_entry;
    uint32_t now_ms;
    int locked; // depth
    int wakes;
    int path_asked;
} fake_lyrics_t;

extern fake_lyrics_t fake_lyrics;

// Nothing plays; the service is as after boot.
void fake_lyrics_reset(void);
// The local player plays `path`, `position_ms` of `duration_ms` in.
void fake_lyrics_play(const char *path, uint32_t position_ms, uint32_t duration_ms);
void fake_lyrics_stop(void);
// Writes `len` bytes under the working folder; returns `name`.
const char *fake_lyrics_file(const char *name, const void *data, size_t len);
