// JPEG and PNG into a 32 x 32 1-bit thumbnail. Pictures are decoded straight
// into the area average, so no decoded image is ever held in memory.
// tools/dither_ref.py does the same arithmetic; change them together.
#pragma once

#include <stdint.h>

#include "aka_tags.h"
#include "aka_tags_io.h"

#define AKA_JPEG_MAX_SIDE 4000
#define AKA_JPEG_PROGRESSIVE_MAX_SIDE 1500
#define AKA_PNG_MAX_SIDE 1500

typedef enum {
    AKA_IMAGE_OK,
    AKA_IMAGE_TOO_LARGE, // too many pixels, or too little memory
    AKA_IMAGE_BAD,       // damaged, or a variant that is not decoded
} aka_image_result_t;

// Gray sums of the picture reduced to at most 32 x 32, aspect kept.
typedef struct {
    uint32_t width; // of the source
    uint32_t height;
    uint32_t out_width; // of the reduced picture
    uint32_t out_height;
    uint32_t sum[AKA_TAGS_COVER_SIDE * AKA_TAGS_COVER_SIDE];
} aka_thumb_t;

// Both sides must be 1..AKA_JPEG_MAX_SIDE.
void aka_thumb_init(aka_thumb_t *thumb, uint32_t width, uint32_t height);

// One source pixel, x < width and y < height, in any order.
void aka_thumb_add(aka_thumb_t *thumb, uint32_t x, uint32_t y, uint8_t gray);

// Dithers (Floyd-Steinberg, serpentine) into a picture with black bars.
void aka_thumb_finish(const aka_thumb_t *thumb, uint8_t bits[AKA_TAGS_COVER_BYTES]);

// Each calls aka_thumb_init() and adds every pixel.
aka_image_result_t aka_jpeg_decode(aka_stream_t *stream, aka_thumb_t *thumb);
aka_image_result_t aka_png_decode(aka_stream_t *stream, aka_thumb_t *thumb);
