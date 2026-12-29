// The stream as the decoder reads it. Plain C, tested on the host.
#include "lyrion_source.h"

#include <string.h>

#include "lyrion_decode.h"

#define WAIT_MS 5

// At least one byte, waiting for it; 0 at the end, -1 broken or aborted.
static int fetch(lyrion_source_t *source, void *out, size_t len)
{
    for (;;) {
        if (atomic_load(source->abort)) {
            return -1;
        }
        // The end is looked at first: bytes put in before it are not missed.
        const bool ended = atomic_load(&source->ring->ended);
        const size_t n = lyrion_ring_read(source->ring, out, len);
        if (n > 0) {
            return (int)n;
        }
        if (ended) {
            return atomic_load(&source->ring->broken) ? -1 : 0;
        }
        lyrion_decode_port_sleep(WAIT_MS);
    }
}

static int source_read(aka_src_t *src, void *buffer, size_t len)
{
    lyrion_source_t *source = (lyrion_source_t *)src;
    size_t n = source->head_len - source->head_used;
    if (n > 0) {
        n = n < len ? n : len;
        memcpy(buffer, source->head + source->head_used, n);
        source->head_used += n;
    } else {
        const int got = fetch(source, buffer, len);
        if (got <= 0) {
            return got;
        }
        n = (size_t)got;
    }
    source->read += n;
    return (int)n;
}

static esp_err_t source_seek(aka_src_t *src, uint64_t offset)
{
    (void)src;
    (void)offset;
    return ESP_ERR_NOT_SUPPORTED;
}

static uint64_t source_tell(aka_src_t *src)
{
    return ((const lyrion_source_t *)src)->read;
}

static int64_t source_size(aka_src_t *src)
{
    (void)src;
    return AKA_SRC_SIZE_UNKNOWN;
}

static void source_close(aka_src_t *src)
{
    (void)src; // the ring is the stream's, and the struct the caller's
}

void lyrion_source_init(lyrion_source_t *source, lyrion_ring_t *ring, const atomic_bool *abort)
{
    *source = (lyrion_source_t){.src = {.read = source_read,
                                        .seek = source_seek,
                                        .tell = source_tell,
                                        .size = source_size,
                                        .close = source_close,
                                        .seekable = false},
                                .ring = ring,
                                .abort = abort};
}

bool lyrion_source_has_header(lyrion_source_t *source)
{
    while (source->head_len < LYRION_HEAD_BYTES) {
        const int got = fetch(source, source->head + source->head_len,
                              LYRION_HEAD_BYTES - source->head_len);
        if (got <= 0) {
            return false;
        }
        source->head_len += (size_t)got;
    }
    const bool wav = memcmp(source->head, "RIFF", 4) == 0
                     && memcmp(source->head + 8, "WAVE", 4) == 0;
    const bool aiff = memcmp(source->head, "FORM", 4) == 0
                      && memcmp(source->head + 8, "AIF", 3) == 0;
    return wav || aiff;
}

bool lyrion_pcm_parse(const lyrion_format_t *format, lyrion_pcm_t *out)
{
    const int size = format->pcm_size - '0'; // 0: 8 bit, which nothing sends
    const int channels = format->pcm_channels - '0';
    const uint32_t rate = lyrion_proto_pcm_rate(format->pcm_rate);
    const bool endian = format->pcm_endian == '0' || format->pcm_endian == '1';
    if (size < 1 || size > 3 || channels < 1 || channels > 2 || rate == 0 || !endian) {
        return false;
    }
    *out = (lyrion_pcm_t){.bytes = (unsigned)size + 1,
                          .channels = (unsigned)channels,
                          .big_endian = format->pcm_endian == '0',
                          .rate = rate};
    return true;
}

static int32_t sample(const uint8_t *p, const lyrion_pcm_t *pcm)
{
    uint32_t value = 0;
    for (unsigned i = 0; i < pcm->bytes; i++) {
        const uint8_t byte = pcm->big_endian ? p[i] : p[pcm->bytes - 1 - i];
        value |= (uint32_t)byte << (24 - 8 * i);
    }
    return (int32_t)value;
}

int lyrion_pcm_read(lyrion_source_t *source, const lyrion_pcm_t *pcm, int32_t *frames, size_t max)
{
    const size_t frame_bytes = (size_t)pcm->bytes * pcm->channels;
    // The bytes go to the end of `frames` and are widened from the front: a
    // frame is never longer than the 8 bytes it becomes.
    uint8_t *raw = (uint8_t *)frames + max * 2 * sizeof(int32_t) - max * frame_bytes;
    size_t have = 0;
    while (have < frame_bytes) {
        const int got = source_read(&source->src, raw + have, max * frame_bytes - have);
        if (got <= 0) {
            return got; // a frame cut off at the end is dropped
        }
        have += (size_t)got;
    }
    while (have % frame_bytes != 0) { // finish the last frame
        const int got = source_read(&source->src, raw + have, frame_bytes - have % frame_bytes);
        if (got <= 0) {
            break;
        }
        have += (size_t)got;
    }
    const size_t count = have / frame_bytes;
    for (size_t i = 0; i < count; i++) {
        const int32_t left = sample(raw + i * frame_bytes, pcm);
        const int32_t right = pcm->channels == 2 ? sample(raw + i * frame_bytes + pcm->bytes, pcm)
                                                 : left;
        frames[2 * i] = left;
        frames[2 * i + 1] = right;
    }
    return (int)count;
}
