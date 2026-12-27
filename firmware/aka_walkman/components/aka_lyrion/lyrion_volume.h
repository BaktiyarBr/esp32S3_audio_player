// What the server may do to the player's volume. A server can ask for full
// volume at any moment, so:
//   - on connecting it can lower the volume, not raise it;
//   - after that a raise on the server is followed one step at a time;
//   - a lowering is applied at once and never ends louder than before;
//   - what the server says right after a key of the player is only noted.
// Volumes are the player's 0..100. No I/O; plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define LYRION_VOLUME_STEP_MS 100   // one step up, about 7 dB a second
#define LYRION_VOLUME_GRACE_MS 3000 // after connecting: no raise at all
#define LYRION_VOLUME_ECHO_MS 1500  // after a key of the player
#define LYRION_VOLUME_NONE (-1)

typedef struct {
    int own;      // the last volume chosen at the player
    int target;   // where the volume is going
    int expected; // what was set last: anything else is the user's doing
    int server;   // the server's last word, LYRION_VOLUME_NONE before it
    uint32_t connected_ms;
    uint32_t echo_until_ms;
    uint32_t step_ms; // when the last step up was made
} lyrion_volume_t;

// `current` is the player's volume now, `last` the state of the connection
// before (all zero for the first). Returns the state for a new one.
lyrion_volume_t lyrion_volume_connect(lyrion_volume_t last, int current, uint32_t now_ms);
// The server is gone: a climb that was under way ends where it is.
lyrion_volume_t lyrion_volume_hold(lyrion_volume_t v);
// The server asks for `wanted`.
lyrion_volume_t lyrion_volume_server(lyrion_volume_t v, int wanted, uint32_t now_ms);
// A key or knob of the player chose `chosen`, which the caller sets.
lyrion_volume_t lyrion_volume_user(lyrion_volume_t v, int chosen, uint32_t now_ms);
// `current` is the player's volume now. Sets `*set` to the volume to set, or
// LYRION_VOLUME_NONE.
lyrion_volume_t lyrion_volume_tick(lyrion_volume_t v, int current, uint32_t now_ms, int *set);
// On leaving: the volume to go back to if the server left it higher than the
// user's own, else LYRION_VOLUME_NONE.
int lyrion_volume_leave(lyrion_volume_t v, int current);
