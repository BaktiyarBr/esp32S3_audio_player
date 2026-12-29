// `ui show demo`: a list of the looks' kit, for tests and for a look at the two
// looks. It shows sample values only, so that it always looks the same.
#include <stdio.h>

#include "aka_look.h"
#include "aka_ui_priv.h"

static const char *const ITEMS[] = {
    "Play", "Pause",  "Battery", "Bluetooth", "Wi-Fi",   "SD card",
    "USB",  "Repeat", "Shuffle", "Lock",      "Speaker",
};
#define ITEM_COUNT ((int)(sizeof(ITEMS) / sizeof(ITEMS[0])))

static aka_list_t list;

static void on_enter(void)
{
    list = aka_list_init(ITEMS, ITEM_COUNT, 1, AKA_LCD_FONT_6X8); // the selection
}

static bool on_event(const aka_event_key_t *key)
{
    const int steps = aka_list_steps(key);
    if (steps != 0) {
        list = aka_list_scroll(list, steps);
        return true;
    }
    if (key->key == AKA_KEY_ENC && key->action == AKA_KEY_PUSH) {
        (void)aka_ui_popup(ITEMS[list.selected], NULL, NULL); // a lost one is logged
        return true;
    }
    return false;
}

static aka_look_row_t row(int index, void *ctx)
{
    (void)ctx;
    static char value[12]; // any int
    snprintf(value, sizeof(value), "%d", index + 1);
    return (aka_look_row_t){.label = ITEMS[index], .value = value};
}

static void draw(void)
{
    aka_look_rows(&(aka_look_list_t){.count = list.count, .selected = list.selected, .row = row});
}

static const aka_screen_ops_t DEMO_OPS = {
    .on_enter = on_enter,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(demo, DEMO_OPS);
