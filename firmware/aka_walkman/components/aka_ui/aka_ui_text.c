// Characters of UTF-8 text.
#include <string.h>

#include "aka_ui_priv.h"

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
