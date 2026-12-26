// Reading for the tag parsers and picture decoders: a file read at any offset
// through one block, and forward-only byte streams on top of it.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define AKA_FILE_BLOCK_BYTES 4096

typedef struct {
    int fd;
    uint64_t size;
    uint64_t block_pos; // file offset of block[0]
    size_t block_len;   // 0: nothing buffered
    bool failed;        // a read error happened
    uint8_t *block;
    int64_t paused_at;
} aka_file_t;

// ESP_ERR_NOT_FOUND, ESP_ERR_NO_MEM, ESP_FAIL (not a regular file).
esp_err_t aka_file_open(const char *path, aka_file_t *file);
void aka_file_close(aka_file_t *file);

// Up to len bytes at `offset`; returns the count, short only at the end of the
// file or on a read error.
size_t aka_file_read(aka_file_t *file, uint64_t offset, void *buffer, size_t len);

typedef struct aka_stream aka_stream_t;

struct aka_stream {
    // Up to len bytes, discarded if buffer is NULL. Returns the count, short
    // only at the end of the stream.
    size_t (*read)(aka_stream_t *stream, void *buffer, size_t len);
};

// A stretch of a file. With `unsync`, the 0x00 after each 0xFF is left out, as
// ID3 unsynchronisation asks.
typedef struct {
    aka_stream_t base;
    aka_file_t *file;
    uint64_t pos;
    uint64_t end;
    bool unsync;
    bool after_ff;
} aka_region_t;

// `end` is cut to the size of the file.
void aka_region_init(aka_region_t *region, aka_file_t *file, uint64_t offset, uint64_t end,
                     bool unsync);

static inline size_t aka_stream_read(aka_stream_t *stream, void *buffer, size_t len)
{
    return stream->read(stream, buffer, len);
}

// All `len` bytes, or false.
static inline bool aka_stream_exact(aka_stream_t *stream, void *buffer, size_t len)
{
    return stream->read(stream, buffer, len) == len;
}

static inline bool aka_stream_skip(aka_stream_t *stream, size_t len)
{
    return stream->read(stream, NULL, len) == len;
}

static inline uint32_t aka_be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static inline uint32_t aka_le32(const uint8_t *p)
{
    return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}

// Long decodes call this now and then, so that lower priority tasks run.
void aka_tags_yield(void);
