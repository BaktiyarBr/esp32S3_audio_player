// The list widget: a value that holds the selection and the scroll position.
#include "aka_ui_priv.h"

#define SCROLLBAR_X (AKA_LCD_WIDTH - 1)
// Left of the scrollbar, a blank column so that an inverted row stands apart.
#define ROW_WIDTH_WITH_BAR (AKA_LCD_WIDTH - 2)
#define THUMB_MIN_PIXELS 3

// Moves the window just far enough to show the selection.
static aka_list_t shown(aka_list_t list)
{
    if (list.selected < list.first) {
        list.first = list.selected;
    } else if (list.selected >= list.first + list.rows) {
        list.first = list.selected - list.rows + 1;
    }
    return list;
}

aka_list_t aka_list_init(const char *const *items, int count, int rows, aka_lcd_font_t font)
{
    return (aka_list_t){
        .items = items,
        .count = items != NULL && count > 0 ? count : 0,
        .rows = rows > 0 ? rows : 1,
        .font = font,
    };
}

aka_list_t aka_list_scroll(aka_list_t list, int steps)
{
    if (list.count == 0) {
        return list;
    }
    // Wide arithmetic: any step count stops at the ends.
    const long long target = (long long)list.selected + steps;
    const long long last = list.count - 1;
    list.selected = target < 0 ? 0 : (int)(target > last ? last : target);
    return shown(list);
}

int aka_list_steps(const aka_event_key_t *key)
{
    if (key->key == AKA_KEY_ENC) {
        return key->action == AKA_KEY_ROTATE ? key->value : 0;
    }
    if (key->action != AKA_KEY_PRESS && key->action != AKA_KEY_REPEAT) {
        return 0;
    }
    if (key->key == AKA_KEY_MX2) {
        return -1;
    }
    return key->key == AKA_KEY_MX3 ? 1 : 0;
}

int aka_list_selected(aka_list_t list)
{
    return list.count > 0 ? list.selected : -1;
}

// The thumb follows the selection, so every step is visible.
static void draw_scrollbar(aka_list_t list, int y, int height)
{
    int thumb = height * list.rows / list.count;
    thumb = thumb < THUMB_MIN_PIXELS ? THUMB_MIN_PIXELS : thumb;
    thumb = thumb > height ? height : thumb;
    const int top = (int)((long long)(height - thumb) * list.selected / (list.count - 1));
    aka_lcd_rect(SCROLLBAR_X, y + top, 1, thumb, AKA_LCD_FILLED, true);
}

void aka_list_draw(aka_list_t list, int y)
{
    const bool overflows = list.count > list.rows;
    const int row_height = aka_ui_cell_height(list.font);
    const int width = overflows ? ROW_WIDTH_WITH_BAR : AKA_LCD_WIDTH;
    const int cell = aka_ui_cell_width(list.font);
    const int text_width = width / cell * cell; // whole characters only

    for (int row = 0; row < list.rows && list.first + row < list.count; row++) {
        const int index = list.first + row;
        const int top = y + row * row_height;
        aka_ui_text_box(0, top, text_width, list.font, list.items[index], 0);
        if (index == list.selected) {
            aka_lcd_invert_rect(0, top, width, row_height);
        }
    }
    if (overflows) {
        draw_scrollbar(list, y, list.rows * row_height);
    }
}
