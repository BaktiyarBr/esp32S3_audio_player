// What the decoder reads: the stream's ring as an aka_src_t, and raw PCM as
// frames. Plain C, tested on the host.
#pragma once

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_src.h"
#include "lyrion_proto.h"
#include "lyrion_ring.h"

#define LYRION_HEAD_BYTES 12 // enough to tell a WAV or AIFF header from samples

typedef struct {
    aka_src_t src; // first: this is what the decoder gets
    lyrion_ring_t *ring;
    const atomic_bool *abort; // set: every read fails at once
    uint8_t head[LYRION_HEAD_BYTES];
    size_t head_len;
    size_t head_used;
    uint64_t read; // bytes handed out
} lyrion_source_t;

// A source over `ring` from where it is. It cannot seek, waits for bytes that
// are still to come, and needs no close.
void lyrion_source_init(lyrion_source_t *source, lyrion_ring_t *ring, const atomic_bool *abort);
// Whether the stream starts with a WAV or AIFF header. Waits for it; nothing is
// lost to the reads that follow.
bool lyrion_source_has_header(lyrion_source_t *source);

typedef struct {
    unsigned bytes; // of one sample: 2, 3 or 4
    unsigned channels;
    bool big_endian;
    uint32_t rate;
} lyrion_pcm_t;

// false for parameters that do not describe raw PCM we can play.
bool lyrion_pcm_parse(const lyrion_format_t *format, lyrion_pcm_t *out);
// Up to `max` frames as left-aligned 32-bit stereo into `frames`; 0 at the end
// of the stream, -1 on an error.
int lyrion_pcm_read(lyrion_source_t *source, const lyrion_pcm_t *pcm, int32_t *frames,
                    size_t max);
