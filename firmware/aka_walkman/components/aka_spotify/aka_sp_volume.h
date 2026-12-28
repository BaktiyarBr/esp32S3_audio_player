// What keeps an app from making the player suddenly loud. A request to be
// quieter is followed at once; one to be louder is approached a step at a time
// and only while sound is heard. The level the user had, or has since set on the
// player itself, comes back when the mode is left. Levels are the player's
// volume, 0..100. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define AKA_SP_VOLUME_STEP_MS 100 // between two steps up, about 4 dB/s

typedef struct {
    int user;    // the user's own level
    int wanted;  // what the app or the user last asked for
    int applied; // what was last set
    uint32_t stepped_ms;
} aka_sp_volume_t;

void aka_sp_volume_start(aka_sp_volume_t *v, int level);

// The app asks for `level`. The returned level is to be set now; -1: none.
int aka_sp_volume_remote(aka_sp_volume_t *v, int level);

// Called all the time with the player's level as it is, and whether sound is
// heard. A level that nothing here has set counts from then on; raised, or
// lowered below the user's own, it is kept as the user's. The returned level is
// to be set now; -1: none.
int aka_sp_volume_step(aka_sp_volume_t *v, int actual, bool heard, uint32_t now_ms);

// Takes in a level that was set on the player since the last step.
void aka_sp_volume_sync(aka_sp_volume_t *v, int actual);

// What the player made of a level that was set: a lower one (the limit of a low
// battery) is where it ends, and no level of the user's.
void aka_sp_volume_got(aka_sp_volume_t *v, int got);

// The level to show in the app: what it asked for.
int aka_sp_volume_shown(const aka_sp_volume_t *v);
// The level to set when the mode is left: the user's.
int aka_sp_volume_user(const aka_sp_volume_t *v);

// Percent to the protocol's 0..65535 and back.
uint32_t aka_sp_volume_to_wire(int level);
int aka_sp_volume_from_wire(uint32_t wire);
