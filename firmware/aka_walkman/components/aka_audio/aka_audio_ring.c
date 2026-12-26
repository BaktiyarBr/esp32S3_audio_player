#include <string.h>

#include "aka_audio_priv.h"

// Frames from position `at` up to the end of the buffer, at most `n`.
static size_t first_part(const audio_ring_t *ring, size_t offset, size_t n)
{
    size_t room = ring->capacity - offset;
    return n < room ? n : room;
}

void audio_ring_copy_in(audio_ring_t *ring, uint64_t at, const int32_t *frames, size_t n)
{
    size_t offset = (size_t)(at % ring->capacity);
    size_t first = first_part(ring, offset, n);
    memcpy(&ring->data[offset * AKA_AUDIO_CHANNELS], frames, first * AUDIO_FRAME_BYTES);
    memcpy(ring->data, &frames[first * AKA_AUDIO_CHANNELS], (n - first) * AUDIO_FRAME_BYTES);
}

void audio_ring_copy_out(const audio_ring_t *ring, uint64_t at, int32_t *frames, size_t n)
{
    size_t offset = (size_t)(at % ring->capacity);
    size_t first = first_part(ring, offset, n);
    memcpy(frames, &ring->data[offset * AKA_AUDIO_CHANNELS], first * AUDIO_FRAME_BYTES);
    memcpy(&frames[first * AKA_AUDIO_CHANNELS], ring->data, (n - first) * AUDIO_FRAME_BYTES);
}
