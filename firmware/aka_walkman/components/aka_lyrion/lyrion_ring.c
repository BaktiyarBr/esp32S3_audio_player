// The stream's byte ring. Plain C, tested on the host.
#include "lyrion_ring.h"

#include <string.h>

void lyrion_ring_init(lyrion_ring_t *ring, void *memory, size_t size)
{
    ring->data = memory;
    ring->size = size;
    lyrion_ring_reset(ring);
}

void lyrion_ring_reset(lyrion_ring_t *ring)
{
    atomic_store(&ring->head, 0);
    atomic_store(&ring->tail, 0);
    atomic_store(&ring->ended, false);
    atomic_store(&ring->broken, false);
}

size_t lyrion_ring_fill(const lyrion_ring_t *ring)
{
    return atomic_load(&ring->head) - atomic_load(&ring->tail);
}

size_t lyrion_ring_space(lyrion_ring_t *ring, uint8_t **at)
{
    const size_t head = atomic_load(&ring->head);
    const size_t free_bytes = ring->size - (head - atomic_load(&ring->tail));
    const size_t offset = head & (ring->size - 1);
    const size_t to_end = ring->size - offset;
    *at = ring->data + offset;
    return free_bytes < to_end ? free_bytes : to_end;
}

void lyrion_ring_commit(lyrion_ring_t *ring, size_t n)
{
    atomic_fetch_add(&ring->head, n);
}

void lyrion_ring_end(lyrion_ring_t *ring, bool broken)
{
    atomic_store(&ring->broken, broken);
    atomic_store(&ring->ended, true);
}

size_t lyrion_ring_read(lyrion_ring_t *ring, void *out, size_t n)
{
    const size_t tail = atomic_load(&ring->tail);
    const size_t fill = atomic_load(&ring->head) - tail;
    const size_t take = n < fill ? n : fill;
    const size_t offset = tail & (ring->size - 1);
    const size_t first = take < ring->size - offset ? take : ring->size - offset;
    memcpy(out, ring->data + offset, first);
    memcpy((uint8_t *)out + first, ring->data, take - first);
    atomic_store(&ring->tail, tail + take);
    return take;
}

lyrion_icy_t lyrion_icy_start(uint32_t interval)
{
    return (lyrion_icy_t){.interval = interval, .sound = interval};
}

size_t lyrion_icy_strip(lyrion_icy_t *icy, uint8_t *data, size_t n)
{
    if (icy->interval == 0) {
        return n;
    }
    size_t kept = 0;
    size_t at = 0;
    while (at < n) {
        if (icy->skip > 0) {
            const size_t drop = n - at < icy->skip ? n - at : icy->skip;
            icy->skip -= (uint32_t)drop;
            at += drop;
        } else if (icy->sound == 0) {
            icy->skip = (uint32_t)data[at++] * 16;
            icy->sound = icy->interval;
        } else {
            const size_t take = n - at < icy->sound ? n - at : icy->sound;
            memmove(data + kept, data + at, take);
            kept += take;
            at += take;
            icy->sound -= (uint32_t)take;
        }
    }
    return kept;
}
