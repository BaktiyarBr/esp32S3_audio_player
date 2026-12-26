// Nokia 5110 (PCD8544) display, 84 x 48 pixels, 1 bit.
//
// Drawing changes a framebuffer only; aka_lcd_flush() sends what differs from
// the screen. Coordinates are pixels from the top left corner; everything
// outside the screen is clipped. Every function runs in the caller's task and
// may be called from several tasks. Draw a frame and flush it from one task to
// keep another task from flushing it half drawn.
//
// A component that draws lists aka_lcd in its PRIV_REQUIRES.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#define AKA_LCD_WIDTH 84
#define AKA_LCD_HEIGHT 48
// One byte holds 8 pixels of a column, bit 0 on top; rows of bytes top down.
#define AKA_LCD_FB_BYTES (AKA_LCD_WIDTH * AKA_LCD_HEIGHT / 8)

#define AKA_LCD_CONTRAST_MAX 127
#define AKA_LCD_CONTRAST_DEFAULT 60
#define AKA_LCD_BACKLIGHT_MAX 100
#define AKA_LCD_BACKLIGHT_DEFAULT 50

typedef enum {
    AKA_LCD_FONT_6X8, // 14 x 6 characters
    AKA_LCD_FONT_4X6, // 21 x 8 characters
} aka_lcd_font_t;

typedef enum {
    AKA_LCD_OUTLINE,
    AKA_LCD_FILLED,
} aka_lcd_fill_t;

void aka_lcd_clear(void);
void aka_lcd_pixel(int x, int y, bool on);
void aka_lcd_line(int x0, int y0, int x1, int y1, bool on);
void aka_lcd_rect(int x, int y, int width, int height, aka_lcd_fill_t fill, bool on);
void aka_lcd_invert_rect(int x, int y, int width, int height);

// Copies a 1-bit picture, set and clear pixels alike. `bits` holds `height`
// rows of (width + 7) / 8 bytes each, the leftmost pixel in the highest bit.
void aka_lcd_bitmap(int x, int y, int width, int height, const uint8_t *bits);

// Writes UTF-8 text with its top left corner at (x, y). Each character fills
// its whole cell. The fonts hold ASCII 32..126, the Latin-1 letters U+00C0..FF
// and Cyrillic U+0410..044F with U+0401 and U+0451; anything else, including a
// broken byte, is drawn as a box. Text never wraps.
void aka_lcd_text(int x, int y, aka_lcd_font_t font, const char *text);

// Sends the changed rows and columns; an unchanged frame sends nothing.
// ESP_ERR_INVALID_STATE if the display did not start.
esp_err_t aka_lcd_flush(void);

// 0..AKA_LCD_CONTRAST_MAX. Takes effect at once.
esp_err_t aka_lcd_set_contrast(int contrast);

// Brightness in percent, 0 is off.
esp_err_t aka_lcd_set_backlight(int percent);
