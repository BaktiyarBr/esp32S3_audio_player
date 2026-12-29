// Parts of the display driver that only this component and its tests use.
#pragma once

#include <stddef.h>

#include "aka_lcd.h"

#define AKA_LCD_BANKS (AKA_LCD_HEIGHT / 8)
#define AKA_LCD_GLYPH_COUNT 226

typedef struct {
    uint8_t bytes[AKA_LCD_FB_BYTES];
} aka_lcd_fb_t;

// Drawing on any framebuffer. Plain C, tested on the host. The public functions
// run these on the driver's own framebuffer.
void aka_fb_clear(aka_lcd_fb_t *fb);
bool aka_fb_get(const aka_lcd_fb_t *fb, int x, int y);
void aka_fb_pixel(aka_lcd_fb_t *fb, int x, int y, bool on);
void aka_fb_line(aka_lcd_fb_t *fb, int x0, int y0, int x1, int y1, bool on);
void aka_fb_rect(aka_lcd_fb_t *fb, int x, int y, int width, int height, aka_lcd_fill_t fill,
                 bool on);
void aka_fb_invert_rect(aka_lcd_fb_t *fb, int x, int y, int width, int height);
void aka_fb_bitmap(aka_lcd_fb_t *fb, int x, int y, int width, int height, const uint8_t *bits);
void aka_fb_text(aka_lcd_fb_t *fb, int x, int y, aka_lcd_font_t font, const char *text);
// aka_fb_text() that draws only the columns in [from, to). Returns the column
// after the last one the text covers there; `from` if it covers none.
int aka_fb_text_within(aka_lcd_fb_t *fb, int x, int y, aka_lcd_font_t font, const char *text,
                       int from, int to);

// Writing a column at a time: a byte of the framebuffer holds 8 rows of one, so
// each byte is changed once.

// Rows of a column, row y in bit y.
typedef uint64_t aka_rows_t;
// The rows from y to below y + height that are on the screen.
aka_rows_t aka_fb_rows(int y, int height);
// Changes column x: the rows in `clear` are cleared, then those in `flip` are
// inverted. Both hold rows of the screen only, as aka_fb_rows() gives them.
void aka_fb_column(aka_lcd_fb_t *fb, int x, aka_rows_t clear, aka_rows_t flip);

// Reads one character of UTF-8 and moves past it. A byte that does not start a
// complete, shortest-form sequence counts as one invalid character. Never reads
// past the terminator: it is not a continuation byte.
uint32_t aka_lcd_next_codepoint(const uint8_t **cursor);

// The driver's framebuffer for a drawing of many pixels, with its lock held
// until the unlock.
aka_lcd_fb_t *aka_lcd_frame_lock(void);
void aka_lcd_frame_unlock(void);

// Glyph columns of both fonts, in the order of glyph_index().
extern const uint8_t aka_lcd_font6x8_columns[AKA_LCD_GLYPH_COUNT][5];
extern const uint8_t aka_lcd_font4x6_columns[AKA_LCD_GLYPH_COUNT][4];

// Row y of the framebuffer as `lcd dump` prints it: '#' on, '.' off.
void aka_lcd_dump_row(const aka_lcd_fb_t *fb, int y, char row[AKA_LCD_WIDTH]);

// Resets and sets up the display, clears it and turns the backlight on.
esp_err_t aka_lcd_start(void);
// aka_lcd_flush() that also reports how many framebuffer bytes it sent.
esp_err_t aka_lcd_flush_counted(size_t *sent_bytes);
// A copy of the driver's framebuffer.
void aka_lcd_snapshot(aka_lcd_fb_t *copy);
