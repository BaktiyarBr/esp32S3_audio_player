// The volume between the player and the server, both 0..100. Plain C, tested on
// the host; one task only.
//
// They are one volume, but a server must never make the player suddenly loud:
//  - on connecting, a louder volume of the server is not taken; the player
//    tells the server its own;
//  - a quieter one is taken at once;
//  - a louder one later is approached one step per tick, and only while the
//    stream is heard, so that nothing rises unheard;
//  - what the server raised is taken back when the mode is left.
// A change on the player (knob, console, ...) is the user's and is reported.
#pragma once

#include <stdbool.h>

typedef struct {
    int own;     // the last volume that the user chose
    int player;  // the player's, as last seen
    int server;  // the server's, as far as known; -1: not yet
    int target;  // where the server wants the player; -1: nowhere
    bool report; // the server is to be told the player's volume
} aka_snap_volume_t;

// The player's volume when the mode starts.
void aka_snap_volume_init(aka_snap_volume_t *volume, int player);
// A new connection: what the last server said is void.
void aka_snap_volume_connected(aka_snap_volume_t *volume);
// The volume in the server's settings.
void aka_snap_volume_server(aka_snap_volume_t *volume, int server);
// Once per tick. `player` is the player's volume now, `audible` whether the
// stream is heard (or about to be). Returns the volume to set, or -1. Set it
// and tell aka_snap_volume_set() what came of it.
int aka_snap_volume_tick(aka_snap_volume_t *volume, int player, bool audible);
// The player's volume after setting what tick() asked for; a limit of the
// player may have kept it below that.
void aka_snap_volume_set(aka_snap_volume_t *volume, int wanted, int player);
// True once after each change that the server is to hear of, with the volume.
bool aka_snap_volume_report(aka_snap_volume_t *volume, int *out);
// What the player's volume should go back to when the mode ends, or -1.
int aka_snap_volume_leave(const aka_snap_volume_t *volume, int player);
