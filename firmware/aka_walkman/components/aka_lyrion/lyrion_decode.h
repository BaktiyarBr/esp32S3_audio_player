// The decoder task's work: the stream in the ring, through a decoder (or as raw
// PCM), into the audio engine. One track follows the other in the same output,
// so that tracks of one rate and depth play without a gap.
//
// One task runs lyrion_decode_step(); another asks and reads the status. Only
// the step opens, writes and closes the audio stream. Plain C, tested on the
// host.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lyrion_port.h"
#include "lyrion_ring.h"

#define LYRION_CHUNK_FRAMES 1152 // decoded at a time

// Between the two tasks.
void lyrion_decode_port_lock(void);
void lyrion_decode_port_unlock(void);
void lyrion_decode_port_sleep(uint32_t ms);

// `ring` is the stream's; `chunk` holds LYRION_CHUNK_FRAMES stereo frames.
void lyrion_decode_init(lyrion_ring_t *ring, int32_t *chunk);

// From the other task. A start takes the place of one that is not under way yet.
void lyrion_decode_ask_start(uint32_t serial, const lyrion_format_t *format);
// Drops the track; `flush` as lyrion_port_decode_stop(). Done when
// lyrion_decode_stopped() is true.
void lyrion_decode_ask_stop(bool flush);
bool lyrion_decode_stopped(void);
void lyrion_decode_ask_pause(bool on);
void lyrion_decode_ask_skip(uint32_t ms);
void lyrion_decode_get(lyrion_decode_t *out);

// Does the next piece of work. Returns how long there is nothing to do.
uint32_t lyrion_decode_step(void);
