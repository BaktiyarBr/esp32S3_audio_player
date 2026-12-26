// Drawing and keys shared by the screens. Plain C, tested on the host.
#include <string.h>

#include "aka_extra_priv.h"

#define COLUMNS_6X8 (AKA_LCD_WIDTH / 6)
#define LINE_BYTES (COLUMNS_6X8 * 4 + 1) // UTF-8

// Bytes of the first `limit` characters; `*count` how many those are.
static size_t take(const char *text, int limit, int *count)
{
    size_t bytes = 0;
    int chars = 0;
    while (text[bytes] != '\0' && chars < limit) {
        bytes++;
        while (((unsigned char)text[bytes] & 0xC0) == 0x80) {
            bytes++;
        }
        chars++;
    }
    *count = chars;
    return bytes;
}

void aka_extra_center(int y, aka_lcd_font_t font, const char *text)
{
    const int cell = font == AKA_LCD_FONT_6X8 ? 6 : 4;
    int chars = 0;
    (void)take(text, AKA_LCD_WIDTH, &chars);
    const int x = (AKA_LCD_WIDTH - chars * cell) / 2;
    aka_lcd_text(x > 0 ? x : 0, y, font, text);
}

void aka_extra_wrap(int y, int rows, const char *text)
{
    for (int row = 0; row < rows && *text != '\0'; row++, y += AKA_UI_ROW_PIXELS) {
        int chars = 0;
        size_t length = take(text, COLUMNS_6X8, &chars);
        if (text[length] != '\0' && text[length] != ' ') {
            // Back to the last space, if the row has one.
            size_t space = length;
            while (space > 0 && text[space] != ' ') {
                space--;
            }
            length = space > 0 ? space : length;
        }
        char line[LINE_BYTES] = "";
        const size_t kept = length < sizeof(line) - 1 ? length : sizeof(line) - 1;
        memcpy(line, text, kept);
        aka_extra_center(y, AKA_LCD_FONT_6X8, line);
        text += length;
        while (*text == ' ') {
            text++;
        }
    }
}

bool aka_extra_close_on_select(const aka_event_key_t *key)
{
    if (key->key != AKA_KEY_ENC || key->action != AKA_KEY_PUSH) {
        return false;
    }
    (void)aka_ui_pop(); // a lost message is logged by the UI
    return true;
}
