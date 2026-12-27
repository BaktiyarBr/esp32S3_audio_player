// What the sound goes through between the USB endpoint and the audio engine: a
// ring of the bytes received, the samples' format, the rate the host is asked
// for, and the loudness. Plain C, tested on the host.
#pragma once

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---------------- the ring (one writer, one reader) ----------------

typedef struct {
    uint8_t *data;
    uint32_t size;     // bytes, a power of two
    atomic_uint head;  // bytes ever written
    atomic_uint tail;  // bytes ever read
    atomic_uint generation; // of the format of what is pushed now
} aka_uac_ring_t;

// `size` must be a power of two.
void aka_uac_ring_init(aka_uac_ring_t *ring, uint8_t *data, uint32_t size);
uint32_t aka_uac_ring_level(const aka_uac_ring_t *ring);
// All of `n` bytes, or nothing (false). The writer's side only.
bool aka_uac_ring_push(aka_uac_ring_t *ring, const uint8_t *bytes, uint32_t n);
// Up to `max` bytes; how many. The reader's side only.
uint32_t aka_uac_ring_pop(aka_uac_ring_t *ring, uint8_t *out, uint32_t max);
// Drops what is in the ring. The reader's side only.
void aka_uac_ring_clear(aka_uac_ring_t *ring);
// The writer says, before it pushes bytes of another format, which one it is.
// A reader that finds another number after a pop must throw those bytes away.
void aka_uac_ring_mark(aka_uac_ring_t *ring, uint32_t generation);
uint32_t aka_uac_ring_generation(const aka_uac_ring_t *ring);

// ---------------- samples ----------------

// Little endian 16 (subslot 2) or 24 bit (subslot 3) stereo to the engine's
// left-aligned 32 bit; `frames` of them.
void aka_uac_unpack(const uint8_t *in, int32_t *out, size_t frames, uint8_t subslot);

// Ramps the first `total` frames of a stream up from silence. `done` of them
// have passed; returns how many have after these.
uint32_t aka_uac_fade_in(int32_t *frames, size_t n, uint32_t done, uint32_t total);

// ---------------- the feedback endpoint ----------------

// The samples per 1 ms frame to ask the host for, as 16.16. `missing` is how
// many frames fewer than wanted are buffered; negative when there are more.
uint32_t aka_uac_feedback(uint32_t rate, int32_t missing);
// The endpoint's bytes: 10.14 in 3 (Linux, macOS, iOS) or 16.16 in 4 (Windows).
// Returns how many.
size_t aka_uac_feedback_pack(uint32_t q16, bool windows, uint8_t out[4]);

// The rate in kHz as text: "44.1", "96".
void aka_uac_rate_text(uint32_t rate, char *out, size_t size);

// ---------------- loudness ----------------

// The DAC's volume for the host's volume (1/256 dB, 0 or less): below the
// player's own volume, never above it. `ramp_db` is how much of the fade-up
// after a connect is still to come. Never below the DAC's -80 dB.
float aka_uac_dac_db(float ceiling_db, int16_t host_volume, int ramp_db);
