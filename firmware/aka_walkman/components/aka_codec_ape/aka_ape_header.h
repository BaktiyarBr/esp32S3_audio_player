// The header and seek table of a Monkey's Audio file. Plain C, tested on the
// host.
#pragma once

#include <stdint.h>

#include "aka_src.h"
#include "esp_err.h"

#define AKA_APE_BLOCKS_PER_FRAME_MAX (1u << 22)
#define AKA_APE_FRAMES_MAX (1u << 18)

typedef struct {
    uint16_t version;
    uint16_t compression; // 1000 (fast) to 5000 (insane)
    uint16_t bits;
    uint16_t channels;    // 1 or 2
    uint32_t sample_rate;
    uint32_t blocks_per_frame;
    uint32_t final_frame_blocks;
    uint32_t frames;
    uint64_t seek_table_offset; // of one little-endian uint32 per frame
    uint64_t first_frame_offset;
} aka_ape_header_t;

// Reads from the start of the file. The source is left anywhere before the
// first frame. ESP_ERR_INVALID_SIZE if the file ends first,
// ESP_ERR_NOT_SUPPORTED for another format or a variant that the decoder lacks.
esp_err_t aka_ape_read_header(aka_src_t *src, aka_ape_header_t *header);
