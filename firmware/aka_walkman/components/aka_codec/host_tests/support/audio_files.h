// Builds WAV and AIFF files for the tests, byte by byte, and reads them back.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_codec.h"

#define BLOB_BYTES 65536

typedef struct {
    uint8_t data[BLOB_BYTES];
    size_t len;
} blob_t;

void put(blob_t *blob, const void *bytes, size_t len);
void put_le(blob_t *blob, uint32_t value, int bytes);
void put_be(blob_t *blob, uint32_t value, int bytes);
// A chunk with its pad byte; `size` is what the header says.
void put_chunk_le(blob_t *blob, const char *id, const void *body, size_t len, uint32_t size);
void put_chunk_be(blob_t *blob, const char *id, const void *body, size_t len);

// A canonical PCM WAV (format tag 1) holding `len` bytes of samples.
void make_wav(blob_t *blob, int channels, uint32_t rate, int bits, const void *samples,
              size_t len);
// AIFF, or AIFC if `compression` is not NULL.
void make_aiff(blob_t *blob, int channels, uint32_t rate, int bits, const char *compression,
               const void *samples, size_t len, uint32_t frames);

// Writes the blob under the working folder and returns its path.
const char *save(const char *name, const blob_t *blob);

// A source over the blob that cannot seek and returns at most 7 bytes a read.
aka_src_t *stream_of(const blob_t *blob);
int streams_open(void);

// Reads to the end; returns the frames and, in *err, the last result.
size_t read_all(aka_codec_t *codec, int32_t *out, size_t max_frames, esp_err_t *err);
