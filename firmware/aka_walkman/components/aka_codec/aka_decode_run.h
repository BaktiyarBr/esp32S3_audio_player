// Decodes a whole file without playing it and measures what came out.
#pragma once

#include "aka_codec.h"

#define AKA_DECODE_NO_SEEK UINT64_MAX
#define AKA_DECODE_BUFFER_FRAMES 4096

typedef struct {
    aka_codec_info_t info;
    uint64_t frames;    // decoded, from the seek point
    uint32_t decode_ms; // in the decoder, card reads included; not the measuring
    uint32_t crc32;     // of the 32-bit little-endian samples
    float rms_l;        // dBFS; a mono file has the same in both
    float rms_r;
} aka_decode_result_t;

// `buffer` holds AKA_DECODE_BUFFER_FRAMES stereo frames. `pause` is called now
// and then so that a long decode lets other tasks run; NULL is allowed.
esp_err_t aka_decode_run(const char *path, uint64_t seek_frame, int32_t *buffer,
                         void (*pause)(void), aka_decode_result_t *result);
