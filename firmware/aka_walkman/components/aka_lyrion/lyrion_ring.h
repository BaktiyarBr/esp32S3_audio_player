// A byte ring between one writer (the network task) and one reader (the decoder
// task), without locks. Plain C, tested on the host.
#pragma once

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *data;
    size_t size;        // a power of two
    atomic_size_t head; // bytes ever written
    atomic_size_t tail; // bytes ever read
    atomic_bool ended;  // the writer is through
    atomic_bool broken; // and did not get all of it
} lyrion_ring_t;

// `memory` holds `size` bytes, a power of two.
void lyrion_ring_init(lyrion_ring_t *ring, void *memory, size_t size);
// Empties it. Only while neither side is at work.
void lyrion_ring_reset(lyrion_ring_t *ring);
size_t lyrion_ring_fill(const lyrion_ring_t *ring);

// Writer: the free space in one piece, 0 when full; then how much was put there.
size_t lyrion_ring_space(lyrion_ring_t *ring, uint8_t **at);
void lyrion_ring_commit(lyrion_ring_t *ring, size_t n);
void lyrion_ring_end(lyrion_ring_t *ring, bool broken);

// A radio stream has a title block after every `interval` bytes of sound: a
// length byte, in units of 16, and that much text.
typedef struct {
    uint32_t interval; // 0: none
    uint32_t sound;    // bytes left before the next length byte
    uint32_t skip;     // bytes of the title block left to drop
} lyrion_icy_t;

lyrion_icy_t lyrion_icy_start(uint32_t interval);
// Takes the title blocks out of `data`, in place; returns what is left.
size_t lyrion_icy_strip(lyrion_icy_t *icy, uint8_t *data, size_t n);

// Reader: up to `n` bytes; 0 when there is nothing now.
size_t lyrion_ring_read(lyrion_ring_t *ring, void *out, size_t n);
