// Where a stage of the stream pipeline puts what it makes of the bytes.
#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct {
    void (*data)(void *ctx, const uint8_t *data, size_t len);
    // What follows needs a decoder of its own.
    void (*boundary)(void *ctx);
    void *ctx;
} aka_stream_sink_t;
