#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_files.h"
#include "unity.h"

#define STREAM_PIECE 7
#define READ_FRAMES 5 // small and odd, to cross every boundary

void put(blob_t *blob, const void *bytes, size_t len)
{
    TEST_ASSERT_TRUE(blob->len + len <= sizeof(blob->data));
    if (len > 0) {
        memcpy(blob->data + blob->len, bytes, len);
    }
    blob->len += len;
}

void put_le(blob_t *blob, uint32_t value, int bytes)
{
    for (int i = 0; i < bytes; i++) {
        const uint8_t byte = (uint8_t)(value >> 8 * i);
        put(blob, &byte, 1);
    }
}

void put_be(blob_t *blob, uint32_t value, int bytes)
{
    for (int i = bytes - 1; i >= 0; i--) {
        const uint8_t byte = (uint8_t)(value >> 8 * i);
        put(blob, &byte, 1);
    }
}

void put_chunk_le(blob_t *blob, const char *id, const void *body, size_t len, uint32_t size)
{
    put(blob, id, 4);
    put_le(blob, size, 4);
    put(blob, body, len);
    put_le(blob, 0, len & 1);
}

void put_chunk_be(blob_t *blob, const char *id, const void *body, size_t len)
{
    put(blob, id, 4);
    put_be(blob, (uint32_t)len, 4);
    put(blob, body, len);
    put_be(blob, 0, len & 1);
}

void make_wav(blob_t *blob, int channels, uint32_t rate, int bits, const void *samples, size_t len)
{
    static blob_t fmt;
    fmt.len = 0;
    put_le(&fmt, 1, 2);
    put_le(&fmt, channels, 2);
    put_le(&fmt, rate, 4);
    put_le(&fmt, rate * channels * bits / 8, 4);
    put_le(&fmt, channels * bits / 8, 2);
    put_le(&fmt, bits, 2);

    blob->len = 0;
    put(blob, "RIFF", 4);
    put_le(blob, (uint32_t)(36 + len), 4);
    put(blob, "WAVE", 4);
    put_chunk_le(blob, "fmt ", fmt.data, fmt.len, (uint32_t)fmt.len);
    put_chunk_le(blob, "data", samples, len, (uint32_t)len);
}

// The 80-bit float of a whole number.
static void put_extended(blob_t *blob, uint32_t value)
{
    int exponent = 31;
    while (exponent > 0 && (value >> exponent) == 0) {
        exponent--;
    }
    put_be(blob, 16383 + exponent, 2);
    put_be(blob, value << (31 - exponent), 4);
    put_be(blob, 0, 4);
}

void make_aiff(blob_t *blob, int channels, uint32_t rate, int bits, const char *compression,
               const void *samples, size_t len, uint32_t frames)
{
    static blob_t comm;
    static blob_t ssnd;
    comm.len = 0;
    put_be(&comm, channels, 2);
    put_be(&comm, frames, 4);
    put_be(&comm, bits, 2);
    put_extended(&comm, rate);
    if (compression != NULL) {
        put(&comm, compression, 4);
        put_be(&comm, 0, 2); // an empty name
    }
    ssnd.len = 0;
    put_be(&ssnd, 0, 4); // offset
    put_be(&ssnd, 0, 4); // block size
    put(&ssnd, samples, len);

    blob->len = 0;
    put(blob, "FORM", 4);
    put_be(blob, (uint32_t)(4 + 8 + comm.len + 8 + ssnd.len), 4);
    put(blob, compression == NULL ? "AIFF" : "AIFC", 4);
    put_chunk_be(blob, "COMM", comm.data, comm.len);
    put_chunk_be(blob, "SSND", ssnd.data, ssnd.len);
}

const char *save(const char *name, const blob_t *blob)
{
    static char path[256];
    snprintf(path, sizeof(path), "./%s", name);
    FILE *file = fopen(path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_size_t(blob->len, fwrite(blob->data, 1, blob->len, file));
    fclose(file);
    return path;
}

typedef struct {
    aka_src_t base;
    const blob_t *blob;
    size_t pos;
} stream_t;

static int open_streams;

static int stream_read(aka_src_t *src, void *buffer, size_t len)
{
    stream_t *stream = (stream_t *)src;
    size_t count = stream->blob->len - stream->pos;
    count = count < len ? count : len;
    count = count < STREAM_PIECE ? count : STREAM_PIECE;
    memcpy(buffer, stream->blob->data + stream->pos, count);
    stream->pos += count;
    return (int)count;
}

static uint64_t stream_tell(aka_src_t *src)
{
    return ((stream_t *)src)->pos;
}

static int64_t stream_size(aka_src_t *src)
{
    (void)src;
    return AKA_SRC_SIZE_UNKNOWN;
}

static void stream_close(aka_src_t *src)
{
    open_streams--;
    free(src);
}

aka_src_t *stream_of(const blob_t *blob)
{
    stream_t *stream = calloc(1, sizeof(*stream));
    TEST_ASSERT_NOT_NULL(stream);
    *stream = (stream_t){
        .base = {.read = stream_read,
                 .tell = stream_tell,
                 .size = stream_size,
                 .close = stream_close},
        .blob = blob,
    };
    open_streams++;
    return &stream->base;
}

int streams_open(void)
{
    return open_streams;
}

size_t read_all(aka_codec_t *codec, int32_t *out, size_t max_frames, esp_err_t *err)
{
    const size_t channels = aka_codec_info(codec)->channels;
    size_t total = 0;
    for (;;) {
        int32_t piece[READ_FRAMES * AKA_CODEC_CHANNELS_MAX];
        size_t got = 0;
        *err = aka_codec_read(codec, piece, READ_FRAMES, &got);
        TEST_ASSERT_TRUE(total + got <= max_frames);
        memcpy(out + total * channels, piece, got * channels * sizeof(*out));
        total += got;
        if (*err != ESP_OK || got == 0) {
            return total;
        }
    }
}
