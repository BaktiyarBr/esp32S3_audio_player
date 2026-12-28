// Box scaling, then Floyd-Steinberg dithering.
#include <string.h>

#include "aka_sp_cover.h"

#define SIDE AKA_SP_COVER_SIDE
#define WHITE 255
#define HALF 128

// The mean of the pixels that fall into one of the 32 x 32 cells.
static int cell(const uint8_t *gray, int width, int height, int x, int y)
{
    const int left = x * width / SIDE;
    const int top = y * height / SIDE;
    int right = (x + 1) * width / SIDE;
    int bottom = (y + 1) * height / SIDE;
    right = right > left ? right : left + 1;
    bottom = bottom > top ? bottom : top + 1;
    long sum = 0;
    for (int row = top; row < bottom; row++) {
        for (int column = left; column < right; column++) {
            sum += gray[row * width + column];
        }
    }
    return (int)(sum / ((right - left) * (bottom - top)));
}

void aka_sp_cover_bits(const uint8_t *gray, int width, int height,
                       uint8_t bits[AKA_SP_COVER_BYTES])
{
    memset(bits, 0, AKA_SP_COVER_BYTES);
    if (width <= 0 || height <= 0) {
        return;
    }
    // The error carried into this row and the next, one cell of room each side.
    int now[SIDE + 2] = {0};
    int below[SIDE + 2] = {0};
    for (int y = 0; y < SIDE; y++) {
        for (int x = 0; x < SIDE; x++) {
            const int value = cell(gray, width, height, x, y) + now[x + 1] / 16;
            const int shown = value < HALF ? 0 : WHITE;
            if (shown == 0) {
                bits[y * SIDE / 8 + x / 8] |= (uint8_t)(0x80u >> (x % 8));
            }
            const int error = value - shown;
            now[x + 2] += error * 7;
            below[x] += error * 3;
            below[x + 1] += error * 5;
            below[x + 2] += error;
        }
        memcpy(now, below, sizeof(now));
        memset(below, 0, sizeof(below));
    }
}
