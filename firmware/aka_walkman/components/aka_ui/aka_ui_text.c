// Text measures and clipped text. aka_lcd_text() cannot clip to a box, so the
// text is drawn into a spare framebuffer and the wanted part is copied over.
#include <string.h>

#include "aka_ui_priv.h"

#define BOX_STRIDE ((AKA_LCD_WIDTH + 7) / 8)
#define TALLEST_CELL 8

// Follows aka_lcd_text.c: a byte that does not start a complete, shortest-form
// sequence is one character.
size_t aka_ui_char_bytes(const char *text)
{
    const uint8_t *bytes = (const uint8_t *)text;
    const uint8_t lead = bytes[0];
    size_t continuations;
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
        return 1;
    }
    for (size_t i = 1; i <= continuations; i++) {
        if ((bytes[i] & 0xC0) != 0x80) {
            return 1;
        }
        codepoint = (codepoint << 6) | (bytes[i] & 0x3Fu);
    }
    return codepoint < minimum ? 1 : 1 + continuations;
}

int aka_ui_chars(const char *text)
{
    int count = 0;
    for (; *text != '\0'; text += aka_ui_char_bytes(text)) {
        count++;
    }
    return count;
}

void aka_ui_copy_text(char *out, size_t size, const char *text)
{
    size_t used = 0;
    while (text[used] != '\0') {
        const size_t next = aka_ui_char_bytes(text + used);
        if (used + next >= size) {
            break;
        }
        used += next;
    }
    memcpy(out, text, used);
    out[used] = '\0';
}

int aka_ui_cell_width(aka_lcd_font_t font)
{
    return font == AKA_LCD_FONT_4X6 ? 4 : 6;
}

int aka_ui_cell_height(aka_lcd_font_t font)
{
    return font == AKA_LCD_FONT_4X6 ? 6 : 8;
}

void aka_ui_text_box(int x, int y, int width, aka_lcd_font_t font, const char *text, int skip)
{
    if (width <= 0) {
        return;
    }
    const int box = width < AKA_LCD_WIDTH ? width : AKA_LCD_WIDTH;
    const int height = aka_ui_cell_height(font);
    const int cell = aka_ui_cell_width(font);

    // Whole characters that are scrolled out are stepped over, so that x stays
    // small for a text of any length.
    int left = -skip;
    while (left <= -cell && *text != '\0') {
        text += aka_ui_char_bytes(text);
        left += cell;
    }
    aka_lcd_fb_t scratch;
    aka_fb_clear(&scratch);
    aka_fb_text(&scratch, left, 0, font, text);

    uint8_t bits[TALLEST_CELL * BOX_STRIDE] = {0};
    const int stride = (box + 7) / 8;
    for (int row = 0; row < height; row++) {
        for (int column = 0; column < box; column++) {
            if (aka_fb_get(&scratch, column, row)) {
                bits[row * stride + column / 8] |= (uint8_t)(0x80u >> (column % 8));
            }
        }
    }
    aka_lcd_bitmap(x, y, box, height, bits);
}
