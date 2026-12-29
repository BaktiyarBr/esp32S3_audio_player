// Widgets for screens: header, status bar, icons, list and marquee. The draw
// functions are for a screen's draw callback only. Coordinates are pixels.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_events.h"
#include "aka_lcd.h"

#define AKA_UI_ICON_PIXELS 8 // icons are square
#define AKA_UI_ROW_PIXELS 8  // height of a header, status bar or 6x8 row

// Animation

// The UI's clock.
uint32_t aka_ui_now_ms(void);
// For a draw callback: asks for another draw `ms` after the start of this one.
void aka_ui_redraw_in(uint32_t ms);

// Icons

typedef enum {
    AKA_ICON_PLAY,
    AKA_ICON_PAUSE,
    AKA_ICON_BATTERY, // full; aka_ui_icon_battery() draws other levels
    AKA_ICON_BLUETOOTH,
    AKA_ICON_WIFI,
    AKA_ICON_SD,
    AKA_ICON_USB,
    AKA_ICON_REPEAT,
    AKA_ICON_SHUFFLE,
    AKA_ICON_LOCK,
    AKA_ICON_SPEAKER,
    AKA_ICON_FOLDER,
    AKA_ICON_NOTE,
    AKA_ICON_COUNT,
} aka_icon_t;

void aka_ui_icon(int x, int y, aka_icon_t icon);
// Battery filled to `percent` (0..100, AKA_SOC_UNKNOWN shows it empty); with
// `charging` a bolt beside a standing battery.
void aka_ui_icon_battery(int x, int y, int percent, bool charging);

// Status bar and header

// Shows or hides an icon in the status bar. Any task, at any time. The UI itself
// sets SD and Wi-Fi from their events.
void aka_ui_status_set(aka_icon_t icon, bool on);
// The icon at the left end of the status bar: where the sound comes from.
// AKA_ICON_NOTE (local files) until set.
void aka_ui_status_source(aka_icon_t icon);
// Source icon, the icons that are on, battery icon and percentage, on the row
// at the top of the screen.
void aka_ui_status_bar(void);
// An inverted title bar at row `y`; `right` (may be NULL) is right-aligned.
void aka_ui_header(int y, const char *title, const char *right);

// List

// A value: the functions return a changed copy. The items are not copied.
typedef struct {
    const char *const *items;
    int count;
    int rows; // visible at once
    aka_lcd_font_t font;
    int selected; // 0 when the list is empty
    int first;    // the top visible item
} aka_list_t;

aka_list_t aka_list_init(const char *const *items, int count, int rows, aka_lcd_font_t font);
// Moves the selection by `steps`, stopping at both ends.
aka_list_t aka_list_scroll(aka_list_t list, int steps);
// The scroll steps of a key event: the knob, or MX2/MX3 pressed or held.
// 0 for every other event.
int aka_list_steps(const aka_event_key_t *key);
// The selected item's index, or -1 for an empty list.
int aka_list_selected(aka_list_t list);
// Draws the rows from `y` down, the selected one inverted, with a 1 px
// scrollbar at the right edge if not all items fit.
void aka_list_draw(aka_list_t list, int y);

// Marquee

// A text in a box that scrolls if it does not fit. Keep the value and restart it
// when the text changes.
typedef struct {
    uint32_t start_ms;
} aka_marquee_t;

aka_marquee_t aka_marquee_start(void);
// Draws into [x, x + width) and asks for the next redraw it needs.
void aka_marquee_draw(aka_marquee_t marquee, int x, int y, int width, aka_lcd_font_t font,
                      const char *text);
