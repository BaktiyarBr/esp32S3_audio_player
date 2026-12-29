// UTF-8 text with the two fixed fonts.
#include <stddef.h>

#include "aka_lcd_priv.h"

#define BOX_GLYPH (AKA_LCD_GLYPH_COUNT - 1)
#define SPACE_GLYPH 0
#define INVALID_CODEPOINT 0xFFFDu

// Glyph order of the font tables (tools/gen_fonts.py).
#define ASCII_FIRST 0x20u
#define ASCII_LAST 0x7Eu
#define NO_BREAK_SPACE 0xA0u
#define LATIN_FIRST 0xC0u
#define LATIN_LAST 0xFFu
#define CYRILLIC_IO_UPPER 0x0401u
#define CYRILLIC_FIRST 0x0410u
#define CYRILLIC_LAST 0x044Fu
#define CYRILLIC_IO_LOWER 0x0451u
#define LATIN_BASE (ASCII_LAST - ASCII_FIRST + 1)
#define CYRILLIC_IO_UPPER_GLYPH (LATIN_BASE + LATIN_LAST - LATIN_FIRST + 1)
#define CYRILLIC_BASE (CYRILLIC_IO_UPPER_GLYPH + 1)
#define CYRILLIC_IO_LOWER_GLYPH (CYRILLIC_BASE + CYRILLIC_LAST - CYRILLIC_FIRST + 1)

_Static_assert(CYRILLIC_IO_LOWER_GLYPH + 1 == BOX_GLYPH, "glyph ranges and tables disagree");

typedef struct {
    int cell_width;
    int cell_height;
    int columns; // stored per glyph; the rest of the cell is blank
    const uint8_t *data;
} font_t;

static const font_t FONTS[] = {
    [AKA_LCD_FONT_6X8] = {6, 8, 5, &aka_lcd_font6x8_columns[0][0]},
    [AKA_LCD_FONT_4X6] = {4, 6, 4, &aka_lcd_font4x6_columns[0][0]},
};

static size_t glyph_index(uint32_t codepoint)
{
    if (codepoint >= ASCII_FIRST && codepoint <= ASCII_LAST) {
        return codepoint - ASCII_FIRST;
    }
    if (codepoint == NO_BREAK_SPACE) {
        return SPACE_GLYPH;
    }
    if (codepoint >= LATIN_FIRST && codepoint <= LATIN_LAST) {
        return LATIN_BASE + (codepoint - LATIN_FIRST);
    }
    if (codepoint >= CYRILLIC_FIRST && codepoint <= CYRILLIC_LAST) {
        return CYRILLIC_BASE + (codepoint - CYRILLIC_FIRST);
    }
    if (codepoint == CYRILLIC_IO_UPPER) {
        return CYRILLIC_IO_UPPER_GLYPH;
    }
    if (codepoint == CYRILLIC_IO_LOWER) {
        return CYRILLIC_IO_LOWER_GLYPH;
    }
    return BOX_GLYPH;
}

// Reads one character and moves past it. A byte that does not start a complete,
// shortest-form sequence counts as one invalid character. Never reads past the
// terminator: it is not a continuation byte.
uint32_t aka_lcd_next_codepoint(const uint8_t **cursor)
{
    const uint8_t *bytes = *cursor;
    const uint8_t lead = bytes[0];
    *cursor = bytes + 1;
    if (lead < 0x80) {
        return lead;
    }
    int continuations;
    uint32_t codepoint;
    uint32_t minimum;
    if ((lead & 0xE0) == 0xC0) {
        continuations = 1;
        codepoint = lead & 0x1Fu;
        minimum = 0x80;
    } else if ((lead & 0xF0) == 0xE0) {
        continuations = 2;
        codepoint = lead & 0x0Fu;
        minimum = 0x800;
    } else if ((lead & 0xF8) == 0xF0) {
        continuations = 3;
        codepoint = lead & 0x07u;
        minimum = 0x10000;
    } else {
        return INVALID_CODEPOINT;
    }
    for (int i = 1; i <= continuations; i++) {
        if ((bytes[i] & 0xC0) != 0x80) {
            return INVALID_CODEPOINT;
        }
        codepoint = (codepoint << 6) | (bytes[i] & 0x3Fu);
    }
    if (codepoint < minimum) {
        return INVALID_CODEPOINT;
    }
    *cursor = bytes + 1 + continuations;
    return codepoint;
}

// The columns in [from, to) of a character's cell, background and all.
static void draw_glyph(aka_lcd_fb_t *fb, int x, int y, const font_t *font, size_t glyph, int from,
                       int to)
{
    const uint8_t *columns = font->data + glyph * (size_t)font->columns;
    const aka_rows_t cell = aka_fb_rows(y, font->cell_height);
    for (int column = 0; column < font->cell_width; column++) {
        if (x + column < from || x + column >= to) {
            continue;
        }
        const aka_rows_t bits = column < font->columns ? columns[column] : 0u;
        // y is above the screen by less than a cell: the caller has checked.
        aka_fb_column(fb, x + column, cell, (y >= 0 ? bits << y : bits >> -y) & cell);
    }
}

int aka_fb_text_within(aka_lcd_fb_t *fb, int x, int y, aka_lcd_font_t font_id, const char *text,
                       int from, int to)
{
    if (text == NULL || (size_t)font_id >= sizeof(FONTS) / sizeof(FONTS[0])) {
        return from;
    }
    const font_t *font = &FONTS[font_id];
    if (y <= -font->cell_height || y >= AKA_LCD_HEIGHT) {
        return from;
    }
    const uint8_t *cursor = (const uint8_t *)text;
    int end = from;
    // Stops at the right edge: no wrap, and x cannot overflow.
    while (*cursor != '\0' && x < to) {
        const size_t glyph = glyph_index(aka_lcd_next_codepoint(&cursor));
        const bool covers = x > from - font->cell_width;
        if (covers) {
            draw_glyph(fb, x, y, font, glyph, from, to);
        }
        x += font->cell_width;
        if (covers) {
            end = x < to ? x : to;
        }
    }
    return end;
}

void aka_fb_text(aka_lcd_fb_t *fb, int x, int y, aka_lcd_font_t font_id, const char *text)
{
    (void)aka_fb_text_within(fb, x, y, font_id, text, 0, AKA_LCD_WIDTH);
}
