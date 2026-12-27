// Takes the ICY metadata blocks out of a stream: after every `metaint` bytes of
// audio comes one byte (length / 16) and that much text. Plain C, tested on the
// host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_stream.h"

#define AKA_ICY_BLOCK_MAX (255 * 16)

typedef struct {
    void (*audio)(void *ctx, const uint8_t *data, size_t len);
    void (*title)(void *ctx, const char *title); // valid during the call
    void *ctx;
} aka_icy_sink_t;

typedef struct {
    uint32_t metaint; // 0: the stream is all audio
    uint32_t audio_left;
    size_t block_bytes; // of the block being collected, 0: none
    size_t block_got;
    char block[AKA_ICY_BLOCK_MAX + 1];
} aka_icy_t;

void aka_icy_reset(aka_icy_t *icy, uint32_t metaint);

void aka_icy_feed(aka_icy_t *icy, const uint8_t *data, size_t len, const aka_icy_sink_t *sink);

// The StreamTitle of a block, as UTF-8. false: the block has none.
bool aka_icy_title(const char *block, char *title, size_t size);
