// The data path of the current track: decoder, transform, audio engine. It
// counts what it pushes, which is how the position of what is heard is known.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_player.h"
#include "aka_player_track.h"

typedef enum {
    AKA_PLAYER_PUMP_MORE,  // there was room: call again
    AKA_PLAYER_PUMP_FULL,  // the ring buffer is full
    AKA_PLAYER_PUMP_DONE,  // the whole track is in the ring buffer
    AKA_PLAYER_PUMP_STUCK, // the output failed
} aka_player_pump_t;

// ESP_ERR_NO_MEM without memory.
esp_err_t aka_player_stream_init(void);
// The open track, on the open output, from `position_ms`, with nothing buffered.
void aka_player_stream_begin(aka_player_track_t *track, uint32_t position_ms);
// Decodes a chunk and puts it into the ring buffer, without waiting. `*failed`
// is set when the track turns out to be damaged; what was decoded still plays.
aka_player_pump_t aka_player_stream_pump(esp_err_t *failed);
// Pumps until the output has what it needs to start.
aka_player_pump_t aka_player_stream_prefill(esp_err_t *failed);
// The open track `track` follows the one whose pump said DONE, in the same
// output with nothing in between. The former is still what is heard, and what
// _position_ms() is about, until _join_heard().
void aka_player_stream_join(aka_player_track_t *track);
// The first frame of the joined track has reached the output.
bool aka_player_stream_join_heard(void);
// From now on the position is that of the joined track.
void aka_player_stream_hand_over(void);
// Position in the track of what is being heard.
uint32_t aka_player_stream_position_ms(void);
esp_err_t aka_player_stream_set_transform(aka_player_transform_fn fn, void *ctx);
