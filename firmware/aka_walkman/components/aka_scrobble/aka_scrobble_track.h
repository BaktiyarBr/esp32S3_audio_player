// The run of one track, from the player's events to the queue entry. Plain C,
// tested on the host.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_scrobble_entry.h"
#include "aka_scrobble_rule.h"

typedef struct {
    aka_scrobble_play_t play;
    aka_scrobble_entry_t entry; // of the track; artist "" for none
    bool playing;               // the player plays, as it last said
    bool heard;                 // this run has been played, and has a start time
} aka_scrobble_track_t;

// What a step is measured against.
typedef struct {
    int64_t now_ms;   // since the player started
    int64_t unix_now; // 0: the clock is not set
    bool fast;        // tests: 5 s are enough
} aka_scrobble_now_t;

// Missing tags: the file's name (without folder and extension, "#n" for a CUE
// track) and "Unknown Artist". `path` NULL or "": the texts stay as they are.
void aka_scrobble_describe(aka_scrobble_entry_t *entry, const char *path, unsigned cue_track);

// A new track: `meta` holds its texts, `duration_ms` its length (0 if unknown).
// NULL: nothing to record until the next one.
void aka_scrobble_track_new(aka_scrobble_track_t *track, const aka_scrobble_entry_t *meta,
                            uint32_t duration_ms, const aka_scrobble_now_t *now);

// Counts the time up to now and notes whether it plays from here on. True once
// per run, when it counts as a play: `*out` is the entry to queue.
bool aka_scrobble_track_step(aka_scrobble_track_t *track, bool playing,
                             const aka_scrobble_now_t *now, aka_scrobble_entry_t *out);
