// Drawing primitives. Every write goes through a clipped position, so nothing
// can land outside the framebuffer.
#include <stdlib.h>
#include <string.h>

#include "aka_lcd_priv.h"

// Half-open range [from, to) of a span after clipping to [0, limit).
typedef struct {
    int from;
    int to;
} span_t;

static span_t clip(int start, int length, int limit)
{
    // Wide arithmetic: start + length must not overflow.
    long long end = (long long)start + (length > 0 ? length : 0);
    span_t span = {.from = start > 0 ? start : 0, .to = end < limit ? (int)end : limit};
    if (end <= 0 || span.from >= span.to) {
        span.from = 0;
        span.to = 0;
    }
    return span;
}

static bool inside(int x, int y)
{
    return x >= 0 && x < AKA_LCD_WIDTH && y >= 0 && y < AKA_LCD_HEIGHT;
}

void aka_fb_clear(aka_lcd_fb_t *fb)
{
    memset(fb->bytes, 0, sizeof(fb->bytes));
}

bool aka_fb_get(const aka_lcd_fb_t *fb, int x, int y)
{
    return inside(x, y) && (fb->bytes[y / 8 * AKA_LCD_WIDTH + x] & (1u << (y % 8))) != 0;
}

void aka_fb_pixel(aka_lcd_fb_t *fb, int x, int y, bool on)
{
    if (!inside(x, y)) {
        return;
    }
    uint8_t *byte = &fb->bytes[y / 8 * AKA_LCD_WIDTH + x];
    const uint8_t mask = (uint8_t)(1u << (y % 8));
    *byte = on ? (uint8_t)(*byte | mask) : (uint8_t)(*byte & ~mask);
}

// Bresenham, both end points included.
void aka_fb_line(aka_lcd_fb_t *fb, int x0, int y0, int x1, int y1, bool on)
{
    const int dx = abs(x1 - x0);
    const int dy = -abs(y1 - y0);
    const int step_x = x0 < x1 ? 1 : -1;
    const int step_y = y0 < y1 ? 1 : -1;
    int error = dx + dy;
    for (;;) {
        aka_fb_pixel(fb, x0, y0, on);
        if (x0 == x1 && y0 == y1) {
            return;
        }
        const int twice = 2 * error;
        if (twice >= dy) {
            error += dy;
            x0 += step_x;
        }
        if (twice <= dx) {
            error += dx;
            y0 += step_y;
        }
    }
}

aka_rows_t aka_fb_rows(int y, int height)
{
    const span_t rows = clip(y, height, AKA_LCD_HEIGHT);
    return ((aka_rows_t)1 << rows.to) - ((aka_rows_t)1 << rows.from);
}

void aka_fb_column(aka_lcd_fb_t *fb, int x, aka_rows_t clear, aka_rows_t flip)
{
    if (x < 0 || x >= AKA_LCD_WIDTH) {
        return;
    }
    for (int i = x; (clear | flip) != 0; i += AKA_LCD_WIDTH, clear >>= 8, flip >>= 8) {
        fb->bytes[i] = (uint8_t)((fb->bytes[i] & ~(uint8_t)clear) ^ (uint8_t)flip);
    }
}

static void fill(aka_lcd_fb_t *fb, int x, int y, int width, int height, bool on)
{
    const span_t columns = clip(x, width, AKA_LCD_WIDTH);
    const aka_rows_t rows = aka_fb_rows(y, height);
    for (int column = columns.from; column < columns.to; column++) {
        aka_fb_column(fb, column, rows, on ? rows : 0);
    }
}

void aka_fb_rect(aka_lcd_fb_t *fb, int x, int y, int width, int height, aka_lcd_fill_t style,
                 bool on)
{
    if (width <= 0 || height <= 0) {
        return;
    }
    if (style == AKA_LCD_FILLED) {
        fill(fb, x, y, width, height, on);
        return;
    }
    // Far edges that do not fit an int are far off the screen: left out.
    const long long right = (long long)x + width - 1;
    const long long bottom = (long long)y + height - 1;
    fill(fb, x, y, width, 1, on);
    fill(fb, x, y, 1, height, on);
    if (bottom < AKA_LCD_HEIGHT) {
        fill(fb, x, (int)bottom, width, 1, on);
    }
    if (right < AKA_LCD_WIDTH) {
        fill(fb, (int)right, y, 1, height, on);
    }
}

void aka_fb_invert_rect(aka_lcd_fb_t *fb, int x, int y, int width, int height)
{
    const span_t columns = clip(x, width, AKA_LCD_WIDTH);
    const aka_rows_t rows = aka_fb_rows(y, height);
    for (int column = columns.from; column < columns.to; column++) {
        aka_fb_column(fb, column, 0, rows);
    }
}

void aka_fb_bitmap(aka_lcd_fb_t *fb, int x, int y, int width, int height, const uint8_t *bits)
{
    if (bits == NULL || width <= 0 || height <= 0) {
        return;
    }
    const size_t stride = ((size_t)width + 7) / 8;
    const span_t columns = clip(x, width, AKA_LCD_WIDTH);
    const span_t rows = clip(y, height, AKA_LCD_HEIGHT);
    for (int row = rows.from; row < rows.to; row++) {
        const uint8_t *line = bits + (size_t)((long long)row - y) * stride;
        for (int column = columns.from; column < columns.to; column++) {
            const size_t offset = (size_t)((long long)column - x);
            aka_fb_pixel(fb, column, row, (line[offset / 8] & (0x80u >> (offset % 8))) != 0);
        }
    }
}

void aka_lcd_dump_row(const aka_lcd_fb_t *fb, int y, char row[AKA_LCD_WIDTH])
{
    for (int x = 0; x < AKA_LCD_WIDTH; x++) {
        row[x] = aka_fb_get(fb, x, y) ? '#' : '.';
    }
}
