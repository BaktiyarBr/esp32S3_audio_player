#include "aka_uac_flow.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define ONE_FRAME_Q16 (1 << 16)
#define FRAMES_PER_S 1000 // USB full speed
#define DAC_MIN_DB (-80.0f)
#define VOLUME_PER_DB 256.0f

void aka_uac_ring_init(aka_uac_ring_t *ring, uint8_t *data, uint32_t size)
{
    ring->data = data;
    ring->size = size;
    atomic_store(&ring->head, 0);
    atomic_store(&ring->tail, 0);
    atomic_store(&ring->generation, 0);
}

uint32_t aka_uac_ring_level(const aka_uac_ring_t *ring)
{
    return atomic_load(&ring->head) - atomic_load(&ring->tail);
}

bool aka_uac_ring_push(aka_uac_ring_t *ring, const uint8_t *bytes, uint32_t n)
{
    const uint32_t head = atomic_load_explicit(&ring->head, memory_order_relaxed);
    const uint32_t tail = atomic_load_explicit(&ring->tail, memory_order_acquire);
    if (n > ring->size - (head - tail)) {
        return false;
    }
    const uint32_t at = head & (ring->size - 1);
    const uint32_t first = n < ring->size - at ? n : ring->size - at;
    memcpy(&ring->data[at], bytes, first);
    memcpy(ring->data, bytes + first, n - first);
    atomic_store_explicit(&ring->head, head + n, memory_order_release);
    return true;
}

uint32_t aka_uac_ring_pop(aka_uac_ring_t *ring, uint8_t *out, uint32_t max)
{
    const uint32_t tail = atomic_load_explicit(&ring->tail, memory_order_relaxed);
    const uint32_t head = atomic_load_explicit(&ring->head, memory_order_acquire);
    const uint32_t n = head - tail < max ? head - tail : max;
    const uint32_t at = tail & (ring->size - 1);
    const uint32_t first = n < ring->size - at ? n : ring->size - at;
    memcpy(out, &ring->data[at], first);
    memcpy(out + first, ring->data, n - first);
    atomic_store_explicit(&ring->tail, tail + n, memory_order_release);
    return n;
}

void aka_uac_ring_clear(aka_uac_ring_t *ring)
{
    atomic_store(&ring->tail, atomic_load(&ring->head));
}

void aka_uac_ring_mark(aka_uac_ring_t *ring, uint32_t generation)
{
    atomic_store(&ring->generation, generation);
}

uint32_t aka_uac_ring_generation(const aka_uac_ring_t *ring)
{
    return atomic_load(&ring->generation);
}

uint32_t aka_uac_fade_in(int32_t *frames, size_t n, uint32_t done, uint32_t total)
{
    for (size_t i = 0; i < n && done < total; i++, done++) {
        frames[2 * i] = (int32_t)((int64_t)frames[2 * i] * done / total);
        frames[2 * i + 1] = (int32_t)((int64_t)frames[2 * i + 1] * done / total);
    }
    return done;
}

void aka_uac_unpack(const uint8_t *in, int32_t *out, size_t frames, uint8_t subslot)
{
    const size_t samples = frames * 2;
    for (size_t i = 0; i < samples; i++, in += subslot) {
        const uint32_t word = subslot == 3 ? (uint32_t)in[0] << 8 | (uint32_t)in[1] << 16
                                                 | (uint32_t)in[2] << 24
                                           : (uint32_t)in[0] << 16 | (uint32_t)in[1] << 24;
        out[i] = (int32_t)word;
    }
}

uint32_t aka_uac_feedback(uint32_t rate, int32_t missing)
{
    const int64_t nominal = (int64_t)rate * ONE_FRAME_Q16 / FRAMES_PER_S;
    // What is missing is asked for over about a second.
    int64_t more = (int64_t)missing * ONE_FRAME_Q16 / FRAMES_PER_S;
    if (more > ONE_FRAME_Q16) {
        more = ONE_FRAME_Q16; // a host takes one frame more or less at most
    } else if (more < -ONE_FRAME_Q16) {
        more = -ONE_FRAME_Q16;
    }
    return (uint32_t)(nominal + more);
}

size_t aka_uac_feedback_pack(uint32_t q16, bool windows, uint8_t out[4])
{
    const uint32_t value = windows ? q16 : q16 >> 2;
    const size_t len = windows ? 4 : 3;
    for (size_t i = 0; i < len; i++) {
        out[i] = (uint8_t)(value >> (8 * i));
    }
    return len;
}

void aka_uac_rate_text(uint32_t rate, char *out, size_t size)
{
    const uint32_t tenth = rate % 1000 / 100;
    if (tenth != 0) {
        snprintf(out, size, "%" PRIu32 ".%" PRIu32, rate / 1000, tenth);
    } else {
        snprintf(out, size, "%" PRIu32, rate / 1000);
    }
}

float aka_uac_dac_db(float ceiling_db, int16_t host_volume, int ramp_db)
{
    const float ceiling = ceiling_db > 0.0f ? 0.0f : ceiling_db;
    const float host = host_volume < 0 ? ceiling + (float)host_volume / VOLUME_PER_DB : ceiling;
    const float wanted = host - (float)(ramp_db > 0 ? ramp_db : 0);
    return wanted < DAC_MIN_DB ? DAC_MIN_DB : wanted;
}
