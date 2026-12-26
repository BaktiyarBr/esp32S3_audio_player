// `ui show demo`: status bar, header, list and marquee, for tests and for a look
// at the widgets. It shows sample values only, so that it always looks the same
// (tests/golden/ui_demo_*.txt).
#include <stdio.h>

#include "aka_ui_priv.h"

#define HEADER_Y 8
#define LIST_Y 16
#define LIST_ROWS 3
#define FOOTER_Y 40
#define MARQUEE_X 10 // right of the selected item's icon
#define MARQUEE_TEXT "Turn the knob to pick an icon, push it for a popup"
#define SAMPLE_PERCENT 76

// In the order of aka_icon_t.
static const char *const ITEMS[AKA_ICON_COUNT] = {
    "Play",   "Pause",   "Battery", "Bluetooth", "Wi-Fi",  "SD card", "USB",
    "Repeat", "Shuffle", "Lock",    "Speaker",   "Folder", "Note",
};

static aka_list_t list;
static aka_marquee_t marquee;

static void on_enter(void)
{
    list = aka_list_init(ITEMS, AKA_ICON_COUNT, LIST_ROWS, AKA_LCD_FONT_6X8);
    marquee = aka_marquee_start();
}

static bool on_event(const aka_event_key_t *key)
{
    const int steps = aka_list_steps(key);
    if (steps != 0) {
        list = aka_list_scroll(list, steps);
        marquee = aka_marquee_start();
        return true;
    }
    if (key->key == AKA_KEY_ENC && key->action == AKA_KEY_PUSH) {
        (void)aka_ui_popup(ITEMS[list.selected], NULL, NULL); // a lost one is logged
        return true;
    }
    return false;
}

static void draw(void)
{
    static const aka_ui_status_t sample = {
        .icons = 1u << AKA_ICON_WIFI | 1u << AKA_ICON_BLUETOOTH | 1u << AKA_ICON_SD |
                 1u << AKA_ICON_USB,
        .source = AKA_ICON_NOTE,
        .battery_percent = SAMPLE_PERCENT,
    };
    char position[24]; // two ints and the slash, whatever their values
    snprintf(position, sizeof(position), "%d/%d", list.selected + 1, list.count);

    aka_ui_status_draw(&sample);
    aka_ui_header(HEADER_Y, "DEMO", position);
    aka_list_draw(list, LIST_Y);
    aka_ui_icon(0, FOOTER_Y, (aka_icon_t)list.selected);
    aka_marquee_draw(marquee, MARQUEE_X, FOOTER_Y, AKA_LCD_WIDTH - MARQUEE_X,
                     AKA_LCD_FONT_6X8, MARQUEE_TEXT);
}

static const aka_screen_ops_t DEMO_OPS = {
    .on_enter = on_enter,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(demo, DEMO_OPS);
