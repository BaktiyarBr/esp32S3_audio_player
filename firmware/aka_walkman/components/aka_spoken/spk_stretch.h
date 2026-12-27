// WSOLA time stretcher: stereo, left-aligned int32 frames, pitch preserved.
// Written for this project (GPL-3.0-or-later). Plain C, tested on the host.
//
// Output is made in hops of 20 ms. Each hop starts where the input, moved on by
// hop * speed, best matches the continuation of the hop before, and is
// cross-faded into it over 10 ms. The weights of the fade add up to one, so no
// output sample is louder than the input.
#pragma once

#include <stddef.h>
#include <stdint.h>

// Frames the input buffer holds; one call may bring up to 4096.
#define SPK_STRETCH_IN_FRAMES 16384
#define SPK_STRETCH_RATE_MAX 48000

typedef struct {
    int32_t *buf;     // SPK_STRETCH_IN_FRAMES stereo frames, the caller's
    size_t fill;      // frames in it
    size_t next;      // where the last hop goes on in the input
    float nominal;    // where the next one would be without the search
    int started;      // a hop has been made
    int hop, overlap, search;
    float speed;
    int bits;         // the output is rounded to this depth
    uint64_t macs;    // multiply-accumulates of the search, for the cost estimate
} spk_stretch_t;

// `speed` 0.5..2.0, `rate` up to SPK_STRETCH_RATE_MAX.
void spk_stretch_init(spk_stretch_t *s, int32_t *buf, uint32_t rate, float speed, int bits);
// Takes `n` frames and writes at most `out_max`; returns how many.
size_t spk_stretch_process(spk_stretch_t *s, const int32_t *in, size_t n, int32_t *out,
                           size_t out_max);
// End of the track: writes what is still held and starts over.
size_t spk_stretch_flush(spk_stretch_t *s, int32_t *out, size_t out_max);
