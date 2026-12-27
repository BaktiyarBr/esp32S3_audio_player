// The sender's volume slider and the player's volume, and the rules that keep a
// sender from making it loud all of a sudden:
//
// - for AKA_AP_VOLUME_GUARD_MS after a sender connects or starts to play, it can
//   only turn the volume down;
// - after that, down is at once and up takes AKA_AP_VOLUME_RISE_PER_S a second;
// - a change made on the player itself ends what the sender asked for; if it
//   goes up it is the user's own level, if it goes down it never makes that one
//   louder (it may be the low-battery limit that lowered a sender's level);
// - on leaving the mode, the volume goes back to where the player's user had it
//   if the sender left it louder.
//
// Plain C, tested on the host. Volumes are the player's 0..100.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define AKA_AP_VOLUME_GUARD_MS 3000u
#define AKA_AP_VOLUME_RISE_PER_S 20u

// AirPlay counts in dB: -30..0 along the slider, -144 for mute.
int aka_ap_volume_percent(float airplay_db);
float aka_ap_volume_airplay_db(int percent);

typedef struct {
    int target;          // where the sender wants it; -1: nowhere
    int user;            // where the player's user left it
    int seen;            // the player's volume as of the last call here
    uint32_t guard_ms;   // when the sender connected or started
    bool guarded;
    uint32_t stepped_ms; // of the last step up, or of the request
} aka_ap_volume_t;

// `now` is the player's volume, here and below.
aka_ap_volume_t aka_ap_volume_start(int now);

// A sender connects or starts to play.
aka_ap_volume_t aka_ap_volume_guard(aka_ap_volume_t volume, uint32_t now_ms);

// The sender's slider.
aka_ap_volume_t aka_ap_volume_request(aka_ap_volume_t volume, int percent, int now,
                                      uint32_t now_ms);

// What the sender asked for is not to be carried out any more.
aka_ap_volume_t aka_ap_volume_cancel(aka_ap_volume_t volume);

// The player's user set `percent` with a key (which is now the player's volume).
aka_ap_volume_t aka_ap_volume_set_by_user(aka_ap_volume_t volume, int percent);

// Takes in a volume that is not the one last seen: it was not set for the sender.
aka_ap_volume_t aka_ap_volume_observe(aka_ap_volume_t volume, int now);

// Every few tens of milliseconds. *next is what to set the player to, or -1.
aka_ap_volume_t aka_ap_volume_step(aka_ap_volume_t volume, int now, uint32_t now_ms, int *next);

// What to set on leaving the mode, or -1 to leave it.
int aka_ap_volume_leave(aka_ap_volume_t volume, int now);
