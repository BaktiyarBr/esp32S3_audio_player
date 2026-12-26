// What aka_dsp talks to, as far as the tests need it. fake_system.c has the
// DAC, the engine's hook, the tags and the port; fake_hooks.c stands in for the
// player where the real one is not linked.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_audio.h"
#include "aka_player.h"
#include "aka_tags.h"

#define FAKE_FILES_MAX 4

typedef struct {
    const char *name; // part of the path
    aka_tags_gain_t track;
    aka_tags_gain_t album;
} fake_file_t;

typedef struct {
    float volume_db;
    int volume_writes;
    esp_err_t volume_err;
    aka_audio_process_fn process;
    fake_file_t files[FAKE_FILES_MAX]; // any other file has no tags
    esp_err_t tags_err;
    int tags_reads;
    esp_err_t lookup_start_err;
    bool lookup_held; // the lookup task does not get to run
    bool lookup_done; // its signal
    uint32_t waited_ms;
    int64_t now_us;
    int64_t tick_us; // added at every reading of the clock
    // fake_hooks.c
    aka_player_transform_fn transform;
    aka_player_volume_fn volume_handler;
    const char *path;  // what the transform is told: NULL for a byte source
    uint32_t serial;   // of the track
} fake_system_t;

extern fake_system_t fake;

void fake_system_reset(void);
// The tags of the file whose path holds `name`.
void fake_tag(const char *name, float gain_db, float peak);
