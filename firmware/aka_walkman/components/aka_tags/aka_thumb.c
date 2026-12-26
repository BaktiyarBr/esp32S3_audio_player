// Area average and dither, in integers. Plain C, tested on the host.
#include <string.h>

#include "aka_image.h"

#define SIDE AKA_TAGS_COVER_SIDE
#define ROW_BYTES (SIDE / 8)
#define WHITE 255
#define THRESHOLD 128

static uint32_t max_u32(uint32_t a, uint32_t b)
{
    return a > b ? a : b;
}

static uint32_t min_u32(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

// The short side in the same proportion, rounded to the nearest, at least 1.
static uint32_t scaled(uint32_t shorter, uint32_t longer)
{
    return max_u32(1, (shorter * SIDE + longer / 2) / longer);
}

void aka_thumb_init(aka_thumb_t *thumb, uint32_t width, uint32_t height)
{
    memset(thumb, 0, sizeof(*thumb));
    thumb->width = width;
    thumb->height = height;
    thumb->out_width = width >= height ? SIDE : scaled(width, height);
    thumb->out_height = height >= width ? SIDE : scaled(height, width);
}

// In units of 1/out_width, source pixel x covers [x*out, (x+1)*out) and target
// pixel d covers [d*width, (d+1)*width). The weight is their overlap.
static uint32_t overlap(uint32_t x, uint32_t d, uint32_t out, uint32_t size)
{
    return min_u32((x + 1) * out, (d + 1) * size) - max_u32(x * out, d * size);
}

void aka_thumb_add(aka_thumb_t *thumb, uint32_t x, uint32_t y, uint8_t gray)
{
    const uint32_t w = thumb->width;
    const uint32_t h = thumb->height;
    const uint32_t ow = thumb->out_width;
    const uint32_t oh = thumb->out_height;
    const uint32_t last_x = ((x + 1) * ow - 1) / w;
    const uint32_t last_y = ((y + 1) * oh - 1) / h;
    for (uint32_t dy = y * oh / h; dy <= last_y; dy++) {
        const uint32_t weighted = gray * overlap(y, dy, oh, h);
        for (uint32_t dx = x * ow / w; dx <= last_x; dx++) {
            thumb->sum[dy * SIDE + dx] += weighted * overlap(x, dx, ow, w);
        }
    }
}

// Errors are kept in sixteenths of a gray level. Row y goes right for even y,
// left for odd; `below` collects the errors for the next row.
static void dither_row(const aka_thumb_t *thumb, uint32_t y, int32_t *carried,
                       int32_t *below, uint8_t *black)
{
    const uint32_t area = thumb->width * thumb->height;
    const int width = (int)thumb->out_width;
    const int step = y % 2 == 0 ? 1 : -1;
    int32_t ahead = 0;
    for (int i = 0; i < width; i++) {
        const int x = step > 0 ? i : width - 1 - i;
        const int32_t gray = (int32_t)((thumb->sum[y * SIDE + (uint32_t)x] + area / 2) / area);
        const int32_t value = gray + ((carried[x] + ahead + 8) >> 4);
        black[x] = value < THRESHOLD;
        const int32_t error = value - (black[x] ? 0 : WHITE);
        ahead = error * 7;
        if (x - step >= 0 && x - step < width) {
            below[x - step] += error * 3;
        }
        below[x] += error * 5;
        if (x + step >= 0 && x + step < width) {
            below[x + step] += error;
        }
    }
}

void aka_thumb_finish(const aka_thumb_t *thumb, uint8_t bits[AKA_TAGS_COVER_BYTES])
{
    const uint32_t left = (SIDE - thumb->out_width) / 2;
    const uint32_t top = (SIDE - thumb->out_height) / 2;
    memset(bits, 0xff, AKA_TAGS_COVER_BYTES); // the bars
    int32_t rows[2][SIDE] = {{0}};
    for (uint32_t y = 0; y < thumb->out_height; y++) {
        uint8_t black[SIDE] = {0};
        int32_t *below = rows[(y + 1) % 2];
        memset(below, 0, sizeof(rows[0]));
        dither_row(thumb, y, rows[y % 2], below, black);
        for (uint32_t x = 0; x < thumb->out_width; x++) {
            if (!black[x]) {
                const uint32_t column = left + x;
                bits[(top + y) * ROW_BYTES + column / 8] &= (uint8_t)~(0x80u >> (column % 8));
            }
        }
    }
}
