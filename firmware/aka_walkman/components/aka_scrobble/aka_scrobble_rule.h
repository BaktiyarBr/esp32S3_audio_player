// When a play counts, and when submitting is due. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define AKA_SCROBBLE_PERIOD_MS (30 * 60 * 1000)

// One run through a track, from its start until the next one starts.
typedef struct {
    bool active;
    bool recorded;
    bool playing; // since the last step
    int64_t last_ms;
    uint32_t played_ms; // time it was heard: not paused, not sought over
    uint32_t duration_ms;
} aka_scrobble_play_t;

aka_scrobble_play_t aka_scrobble_play_start(uint32_t duration_ms, int64_t now_ms);

// Counts the time since the last step if it was playing then, and notes whether
// it is now. True once per run: when a track over 30 s has been played for half
// its length or 4 minutes. `fast` (tests): over 5 s, for 5 s.
bool aka_scrobble_play_step(aka_scrobble_play_t *play, bool playing_now, int64_t now_ms,
                            bool fast);

typedef struct {
    int64_t now_ms;
    bool wifi_up;
    bool local_mode;
    bool queued;    // the queue is not empty
    bool triggered; // Wi-Fi came up, something was recorded, new tokens or a clock
    bool forced;    // `scrobble flush`
    bool retry_due;
    bool may_wake; // Wi-Fi may be switched on unasked
    unsigned configured; // services
    unsigned ready;      // of those, the ones not waiting after a failure
} aka_scrobble_facts_t;

typedef struct {
    unsigned services; // to submit to now; 0: nothing to do
    bool acquire;      // Wi-Fi has to be switched on for it
} aka_scrobble_plan_t;

// `*periodic_ms` is when the next of the half-hourly tries is due; it moves on
// when that time has come.
aka_scrobble_plan_t aka_scrobble_plan(const aka_scrobble_facts_t *facts, int64_t *periodic_ms);
