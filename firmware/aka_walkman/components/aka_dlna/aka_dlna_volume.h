// A control point's volume and mute, and the rules that keep it from making the
// player loud all of a sudden (the same as for an AirPlay sender, ticket 038):
//
// - down, and mute, are at once;
// - up takes AKA_DLNA_VOLUME_RISE_PER_S a second, and only while its music is
//   heard: asked for while nothing plays, it waits;
// - for AKA_DLNA_VOLUME_GUARD_MS after playing starts from a stop, up waits too;
// - a change made on the player itself ends what the control point asked for;
// - on leaving, and when something else takes the player, the volume goes back
//   to where the player's user had it if the control point left it louder, or
//   muted.
//
// Plain C, tested on the host. Volumes are the player's 0..100.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define AKA_DLNA_VOLUME_GUARD_MS 3000u
#define AKA_DLNA_VOLUME_RISE_PER_S 20u

typedef struct {
    int target;          // where the control point wants it; -1: nowhere
    int before_mute;     // while muted, what unmuting goes back to; else -1
    int user;            // where the player's user left it
    int seen;            // the player's volume as of the last call here
    bool guarded;
    uint32_t guard_ms;   // when playing started
    uint32_t stepped_ms; // of the last step up, or of the last wait
} aka_dlna_volume_t;

// `now` is the player's volume, here and below.
aka_dlna_volume_t aka_dlna_volume_start(int now);
// Playing starts from a stop.
aka_dlna_volume_t aka_dlna_volume_guard(aka_dlna_volume_t volume, uint32_t now_ms);
aka_dlna_volume_t aka_dlna_volume_request(aka_dlna_volume_t volume, int percent, int now,
                                          uint32_t now_ms);
aka_dlna_volume_t aka_dlna_volume_mute(aka_dlna_volume_t volume, bool on, int now,
                                       uint32_t now_ms);
// Every few tens of milliseconds. `heard`: the control point's music plays.
// *next is what to set the player to, or -1.
aka_dlna_volume_t aka_dlna_volume_step(aka_dlna_volume_t volume, int now, uint32_t now_ms,
                                       bool heard, int *next);
// What a control point is told: what it asked for, else what the player has.
int aka_dlna_volume_report(aka_dlna_volume_t volume, int now);
bool aka_dlna_volume_muted(aka_dlna_volume_t volume, int now);
// What to set on giving the player back, or -1 to leave it.
int aka_dlna_volume_leave(aka_dlna_volume_t volume, int now);
