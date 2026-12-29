// The three codecs of a Snapcast stream, to interleaved stereo frames of
// left-aligned 32-bit samples. PCM is converted here, FLAC frames go to
// aka_codec_flac, Opus packets to the libopus of aka_codec_vorbis. Plain C,
// tested on the host.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_snap_proto.h"
#include "esp_err.h"

typedef struct aka_snap_decoder aka_snap_decoder_t;

typedef struct {
    uint32_t rate;
    uint8_t bits; // 16, 24 or 32: what the output is opened with
} aka_snap_format_t;

// A piece of a chunk, in order. `offset` counts the chunk's frames before it.
typedef void (*aka_snap_emit_fn)(void *ctx, const int32_t *frames, size_t n, size_t offset);

// For the stream that `header` describes. ESP_ERR_NOT_SUPPORTED: a codec or a
// variant that cannot be played; ESP_ERR_NO_MEM; ESP_FAIL: a damaged header.
esp_err_t aka_snap_decoder_open(const aka_snap_codec_header_t *header, aka_snap_decoder_t **out,
                                aka_snap_format_t *format);
// One whole chunk. ESP_FAIL: damaged; what was decoded before the damage has
// been emitted.
esp_err_t aka_snap_decoder_decode(aka_snap_decoder_t *decoder, const uint8_t *data, size_t len,
                                  aka_snap_emit_fn emit, void *ctx);
// NULL is allowed.
void aka_snap_decoder_close(aka_snap_decoder_t *decoder);

// The length of the FLAC frame at the start of `data`, which holds one or more
// whole frames: up to the next header that follows a frame whose CRC-16 fits,
// else all of it.
size_t aka_snap_flac_frame_len(const uint8_t *data, size_t len);
