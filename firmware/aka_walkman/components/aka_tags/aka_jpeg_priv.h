// Shared inside the JPEG decoder.
#pragma once

#include "aka_image.h"

#define AKA_HUFF_FAST_BITS 9

typedef struct {
    uint16_t fast[1 << AKA_HUFF_FAST_BITS]; // length << 8 | symbol; 0: longer
    int32_t max_code[17];                   // of each length, -1 if none
    int32_t offset[17];                     // symbols[code + offset[length]]
    uint8_t symbols[256];
} aka_huff_t;

// The bytes of the file, and the bits of a scan on top of them.
typedef struct {
    aka_stream_t *stream;
    uint8_t buffer[512];
    size_t len;
    size_t at;
    uint32_t acc;
    int bits;         // unread bits, at the low end of acc
    uint8_t marker;   // met inside a scan and not handled yet; 0 none
    uint32_t starved; // bytes made up because the scan data had ended
} aka_bits_t;

// The next byte of the file, or -1 at its end.
int aka_bits_byte(aka_bits_t *bits);

// The next marker code, skipping what is left of a scan; -1 at the end.
int aka_bits_marker(aka_bits_t *bits);

// Forgets the unread bits: at the start of a scan and at a restart.
void aka_bits_reset(aka_bits_t *bits);

// False if the counts do not make a prefix code of `total` symbols.
bool aka_huff_build(aka_huff_t *table, const uint8_t counts[16], const uint8_t *symbols,
                    int total);

// The next symbol, or -1 for a code that is not in the table.
int aka_huff_decode(aka_bits_t *bits, const aka_huff_t *table);

// The next `count` bits, 0..16.
uint32_t aka_bits_get(aka_bits_t *bits, int count);

// `size` bits as a signed JPEG value.
int aka_bits_value(aka_bits_t *bits, int size);

// The inverse DCT at size x size samples (1, 2, 4 or 8), the same integer
// arithmetic as libjpeg's "islow" and reduced-size transforms. `block` and
// `quant` are in row order.
void aka_jpeg_idct(const int16_t block[64], const uint16_t quant[64], int size,
                   uint8_t out[64]);

#define AKA_JPEG_COMPONENTS_MAX 3
#define AKA_JPEG_TABLES 4

typedef struct {
    uint8_t id;
    uint8_t h; // sampling factors
    uint8_t v;
    uint8_t quant;
    uint8_t dc_table; // of the current scan
    uint8_t ac_table;
    int32_t dc_previous;
} aka_jpeg_component_t;

typedef struct {
    aka_bits_t bits;
    aka_huff_t dc[AKA_JPEG_TABLES];
    aka_huff_t ac[AKA_JPEG_TABLES];
    bool dc_defined[AKA_JPEG_TABLES];
    bool ac_defined[AKA_JPEG_TABLES];
    uint16_t quant[AKA_JPEG_TABLES][64]; // in row order
    aka_jpeg_component_t component[AKA_JPEG_COMPONENTS_MAX];
    int count; // of components; 0 before the frame header
    uint32_t width;
    uint32_t height;
    uint32_t mcus_x;
    uint32_t mcus_y;
    uint32_t restart_interval;
    bool progressive;
    bool rgb; // an Adobe marker said so
    bool decoded; // at least one scan carried the luma
    int block_size; // samples a block becomes: 8, 4, 2 or 1
    uint32_t out_width;
    uint32_t out_height;
    int16_t *coefficients; // progressive: the luma blocks
    uint32_t blocks_x;
    uint32_t blocks_y;
    aka_thumb_t *thumb;
    // The current scan.
    aka_jpeg_component_t *scan[AKA_JPEG_COMPONENTS_MAX];
    int scan_count;
    int ss;
    int se;
    int ah;
    int al;
    uint32_t eob_run;
} aka_jpeg_t;

// Row-order position of the n-th coefficient of the file.
extern const uint8_t aka_jpeg_zigzag[64];

static inline uint32_t aka_jpeg_divide_up(uint32_t a, uint32_t b)
{
    return (a + b - 1) / b;
}

// Transforms a luma block and adds its samples to the thumbnail.
void aka_jpeg_put_block(aka_jpeg_t *jpeg, const int16_t block[64], uint32_t x, uint32_t y);

// Decodes the scan whose header has been read. False on damaged data.
bool aka_jpeg_scan_decode(aka_jpeg_t *jpeg);
