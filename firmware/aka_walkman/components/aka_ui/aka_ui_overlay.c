// Toast and popup: a framed box of up to three lines over the current screen.
#include <string.h>

#include "aka_ui_priv.h"

#define BOX_FONT AKA_LCD_FONT_6X8
#define LINE_CHARS 13 // inside the frame
#define LINE_MAX 3
#define LINE_BYTES (LINE_CHARS * 4 + 1)
#define BOX_PADDING 2 // frame and a blank line, above and below
#define POPUP_HINT "OK"

typedef struct {
    int count;
    char lines[LINE_MAX][LINE_BYTES];
} wrapped_t;

// One line of at most LINE_CHARS characters, broken at the last space if the
// text goes on. Returns where the next line starts.
static const char *take_line(const char *text, char line[LINE_BYTES])
{
    const char *end = text;
    const char *space = NULL;
    for (int chars = 0; *end != '\0' && *end != '\n' && chars < LINE_CHARS; chars++) {
        if (*end == ' ') {
            space = end;
        }
        end += aka_ui_char_bytes(end);
    }
    const bool cut = *end != '\0' && *end != '\n' && *end != ' ';
    if (cut && space != NULL) {
        end = space;
    }
    const size_t length = (size_t)(end - text);
    memcpy(line, text, length);
    line[length] = '\0';
    while (*end == ' ') {
        end++;
    }
    return *end == '\n' ? end + 1 : end;
}

static wrapped_t wrap(const char *text)
{
    wrapped_t wrapped = {0};
    while (*text != '\0' && wrapped.count < LINE_MAX) {
        text = take_line(text, wrapped.lines[wrapped.count]);
        wrapped.count++;
    }
    return wrapped;
}

// The framed, cleared box and the text, centred; `extra` rows are left below.
// Returns the y of the first of those.
static int draw_box(const char *text, int extra)
{
    const wrapped_t wrapped = wrap(text);
    const int rows = (wrapped.count > 0 ? wrapped.count : 1) + extra;
    const int height = rows * AKA_UI_ROW_PIXELS + 2 * BOX_PADDING;
    const int top = (AKA_LCD_HEIGHT - height) / 2;

    aka_lcd_rect(0, top, AKA_LCD_WIDTH, height, AKA_LCD_FILLED, false);
    aka_lcd_rect(0, top, AKA_LCD_WIDTH, height, AKA_LCD_OUTLINE, true);
    int y = top + BOX_PADDING;
    for (int i = 0; i < wrapped.count; i++, y += AKA_UI_ROW_PIXELS) {
        const int width = aka_ui_chars(wrapped.lines[i]) * aka_ui_cell_width(BOX_FONT);
        aka_lcd_text((AKA_LCD_WIDTH - width) / 2, y, BOX_FONT, wrapped.lines[i]);
    }
    return top + height - BOX_PADDING - extra * AKA_UI_ROW_PIXELS;
}

void aka_ui_toast_draw(const char *text)
{
    draw_box(text, 0);
}

void aka_ui_popup_draw(const char *text)
{
    const int y = draw_box(text, 1);
    const int width = (int)strlen(POPUP_HINT) * aka_ui_cell_width(BOX_FONT);
    const int x = (AKA_LCD_WIDTH - width) / 2;
    aka_lcd_text(x, y, BOX_FONT, POPUP_HINT);
    aka_lcd_invert_rect(x - 1, y, width + 1, AKA_UI_ROW_PIXELS);
}
