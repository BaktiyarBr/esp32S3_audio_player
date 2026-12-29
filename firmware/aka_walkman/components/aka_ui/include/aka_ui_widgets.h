// What screens share besides the looks' kit (aka_look.h): the UI's clock, the
// states the player is in, and the selection in a list.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_events.h"
#include "aka_lcd.h"

// Animation

// The UI's clock.
uint32_t aka_ui_now_ms(void);
// For a draw callback: asks for another draw `ms` after the start of this one.
void aka_ui_redraw_in(uint32_t ms);

// States

typedef enum {
    AKA_ICON_PLAY,
    AKA_ICON_PAUSE,
    AKA_ICON_BATTERY,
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

// Says that a state holds or no longer does; a change draws the screen again.
// Any task, at any time. The UI itself sets SD and Wi-Fi from their events.
void aka_ui_status_set(aka_icon_t icon, bool on);
// Where the sound comes from. AKA_ICON_NOTE (local files) until set.
void aka_ui_status_source(aka_icon_t icon);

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
