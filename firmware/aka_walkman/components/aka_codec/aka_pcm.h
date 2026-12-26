// What the WAV and AIFF decoders share: both are chunked containers around
// uncompressed samples. They only differ in their header chunks.
#pragma once

#include "aka_codec.h"

#define AKA_PCM_HEADER_BYTES 12 // "RIFF"/"FORM", size, form type
#define AKA_PCM_UNBOUNDED UINT64_MAX
#define AKA_PCM_FILE_CHANNELS_MAX 32

typedef enum {
    AKA_PCM_U8,
    AKA_PCM_S8,
    AKA_PCM_S16LE,
    AKA_PCM_S16BE,
    AKA_PCM_S24LE,
    AKA_PCM_S24BE,
    AKA_PCM_S32LE,
    AKA_PCM_S32BE,
    AKA_PCM_F32LE,
} aka_pcm_format_t;

size_t aka_pcm_sample_bytes(aka_pcm_format_t format);

// Converts `count` samples to left-aligned 32-bit. `src` may be `dst` itself;
// otherwise the two must not overlap.
void aka_pcm_to_s32(int32_t *dst, const void *src, size_t count, aka_pcm_format_t format);

uint16_t aka_pcm_le16(const uint8_t *bytes);
uint32_t aka_pcm_le32(const uint8_t *bytes);
uint16_t aka_pcm_be16(const uint8_t *bytes);
uint32_t aka_pcm_be32(const uint8_t *bytes);

// One open stream. The header parsers fill in the first group.
typedef struct {
    aka_pcm_format_t format;
    uint16_t file_channels;
    uint32_t sample_rate;
    uint8_t bit_depth;
    uint64_t data_offset;
    uint64_t data_bytes;      // AKA_PCM_UNBOUNDED: up to the end of the stream
    uint64_t frames_declared; // AKA_PCM_UNBOUNDED: data_bytes decides
    // Set up by aka_pcm_open_chunks().
    aka_src_t *src;
    bool must_be_complete; // ending before data_bytes is an error
    bool cut_short;        // the file is known to hold less than it declares
    uint64_t frame;        // of the next read
} aka_pcm_t;

// A container: its chunk ids and how to read the two that matter. A parser is
// called with the source at the chunk's body and may read up to `size` bytes.
typedef struct {
    bool big_endian;
    bool must_be_complete;
    const char *format_id;
    const char *data_id;
    esp_err_t (*parse_format)(aka_src_t *src, uint32_t size, aka_pcm_t *pcm);
    esp_err_t (*parse_data)(aka_src_t *src, uint32_t size, aka_pcm_t *pcm);
} aka_pcm_container_t;

// Reads the file header. ESP_ERR_INVALID_SIZE if the stream is shorter.
esp_err_t aka_pcm_read_header(aka_src_t *src, uint8_t header[AKA_PCM_HEADER_BYTES]);

// Walks the chunks after the header, in any order, and returns the decoder state
// positioned at the samples.
esp_err_t aka_pcm_open_chunks(aka_src_t *src, const aka_pcm_container_t *container,
                              void **state);

// Whether `head` starts with `magic` and, at offset 8, `form`, as far as it
// goes: a file cut inside its header is recognised, and then called truncated.
bool aka_pcm_probe(const uint8_t *head, size_t len, const char *magic, const char *form);

// The other operations of struct aka_decoder_ops.
esp_err_t aka_pcm_info(void *state, aka_codec_info_t *info);
esp_err_t aka_pcm_read(void *state, int32_t *frames, size_t max_frames, size_t *got);
esp_err_t aka_pcm_seek(void *state, uint64_t frame, uint64_t *got);
void aka_pcm_close(void *state);
