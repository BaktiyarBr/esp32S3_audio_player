// The part of Rockbox's ASF header (libasf/asf.h) that libwma reads.
#pragma once

#include <stdint.h>

#define ASF_CODEC_ID_WMAV1 0x160
#define ASF_CODEC_ID_WMAV2 0x161
#define ASF_WFX_EXTRA_MAX 46

typedef struct {
    uint16_t codec_id;
    uint16_t channels;
    uint32_t rate;
    uint32_t bitrate; // bits per second
    uint16_t blockalign;
    uint16_t bitspersample;
    uint16_t datalen; // bytes used in data
    uint8_t data[ASF_WFX_EXTRA_MAX];
} asf_waveformatex_t;
