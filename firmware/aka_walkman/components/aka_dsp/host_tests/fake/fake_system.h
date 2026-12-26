// What aka_dsp talks to, as far as the tests need it.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_audio.h"
#include "aka_player.h"
#include "aka_tags.h"

typedef struct {
    float volume_db;
    int volume_writes;
    esp_err_t volume_err;
    aka_audio_process_fn process;
    aka_player_transform_fn transform;
    const char *current; // path of the current queue entry; NULL: none
    const char *neighbour; // entry 1; NULL: none
    int moves_on_get;      // reads after which the current index moves to 0
    aka_tags_gain_t track_gain;
    aka_tags_gain_t album_gain;
    esp_err_t tags_err;
    int tags_reads;
    int64_t now_us;
    int64_t tick_us; // added at every reading of the clock
} fake_system_t;

extern fake_system_t fake;

void fake_reset(void);
