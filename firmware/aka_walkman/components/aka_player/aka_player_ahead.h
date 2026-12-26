// The queue's next entry, opened before the current one ends, so that nothing
// has to be read from the card between them. Used by the player task only.
#pragma once

#include <stdbool.h>

#include "aka_player_track.h"

typedef enum {
    AKA_PLAYER_AHEAD_NONE,
    AKA_PLAYER_AHEAD_READY,  // open, nothing read from it
    AKA_PLAYER_AHEAD_FAILED, // it would not open
    AKA_PLAYER_AHEAD_JOINED, // being decoded into the output
} aka_player_ahead_state_t;

typedef struct {
    aka_player_ahead_state_t state;
    aka_queue_entry_t entry; // unless NONE
    aka_player_track_t *track;
    esp_err_t damage; // met while JOINED, reported once it is heard
} aka_player_ahead_t;

bool aka_player_same_entry(const aka_queue_entry_t *a, const aka_queue_entry_t *b);

// Makes `ahead` hold what the queue gives when the current track runs out,
// opened in `spare`. Not to be called while JOINED.
void aka_player_ahead_update(aka_player_ahead_t *ahead, aka_player_track_t *spare);

// Closes what is open. Safe in every state.
void aka_player_ahead_drop(aka_player_ahead_t *ahead);

// READY, and playable in the output that is open for `current`.
bool aka_player_ahead_fits(const aka_player_ahead_t *ahead, const aka_codec_info_t *current);
