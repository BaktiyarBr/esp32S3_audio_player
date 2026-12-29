// A value that holds the selection and the scroll position of a list.
#include "aka_ui_priv.h"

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
