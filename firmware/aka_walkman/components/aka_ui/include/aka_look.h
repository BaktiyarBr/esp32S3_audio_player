// The two looks of the player, Cassette and Loud type, after design/lcd/. A
// screen says what it shows and this kit draws it in the look that is chosen:
//
//   static aka_look_row_t row(int index, void *ctx)
//   {
//       return (aka_look_row_t){.label = names[index]};
//   }
//   static void draw(void)
//   {
//       aka_look_rows(&(aka_look_list_t){.count = 3, .selected = at, .row = row});
//   }
//
// The draw functions are for a screen's draw callback only. Each one but the
// toast and the poster draws the whole screen. Text that is too long for its
// place scrolls. Animations are the kit's: it asks for the draws it needs.
#pragma once

#include <stdbool.h>

#include "aka_lcd_type.h"

// ---------------- what the user chose ----------------
// Any task, at any time.

typedef enum {
    AKA_LOOK_CASSETTE,
    AKA_LOOK_LOUD,
} aka_look_t;

typedef enum {
    AKA_MOTION_AUTO, // moves while the backlight is on or dimmed
    AKA_MOTION_ON,
    AKA_MOTION_OFF,
} aka_motion_t;

aka_look_t aka_look(void);
// A value that is no look counts as AKA_LOOK_CASSETTE.
void aka_look_set(aka_look_t look);
// A value that is no motion counts as AKA_MOTION_AUTO.
void aka_look_motion_set(aka_motion_t motion);
// Whether pictures may move now.
bool aka_ui_may_move(void);

// ---------------- icons, 21 x 21 pixels ----------------

#define AKA_LOOK_ICON_PIXELS 21

typedef enum {
    AKA_LOOK_ICON_LIBRARY,
    AKA_LOOK_ICON_RADIO,
    AKA_LOOK_ICON_BLUETOOTH,
    AKA_LOOK_ICON_LYRICS,
    AKA_LOOK_ICON_ALARM,
    AKA_LOOK_ICON_SETTINGS,
    AKA_LOOK_ICON_QUEUE,
    AKA_LOOK_ICON_SOURCES,
    AKA_LOOK_ICON_VISUALIZER,
    AKA_LOOK_ICON_SLEEP,
    AKA_LOOK_ICON_INFO,
    AKA_LOOK_ICON_UPDATE,
    AKA_LOOK_ICON_USB,
    AKA_LOOK_ICON_WIFI,
    AKA_LOOK_ICON_SEARCH,
    AKA_LOOK_ICON_BATTERY,
    AKA_LOOK_ICON_PHONE,
    AKA_LOOK_ICON_SPOKEN,
    AKA_LOOK_ICON_MPD,
    AKA_LOOK_ICON_DLNA,
    AKA_LOOK_ICON_PROFILES,
    AKA_LOOK_ICON_COUNT,
} aka_look_icon_t;

// Draws the icon in `ink`, AKA_INK_DARK or AKA_INK_CLEAR; its cut-outs take the
// other one. An unknown icon draws nothing.
void aka_look_icon(int x, int y, aka_look_icon_t icon, aka_ink_t ink);

// ---------------- screens ----------------

typedef struct {
    const char *label;
    const char *value; // NULL or "": none
} aka_look_row_t;

// Row `index` of a list. The texts need to stay valid until the next call only.
typedef aka_look_row_t (*aka_look_row_fn)(int index, void *ctx);

typedef struct {
    int count;
    int selected; // 0..count - 1
    aka_look_row_fn row;
    void *ctx;
    // The values are what the list is about, as in settings: they show in every
    // row. Without it only the chosen row shows its value in Cassette.
    bool values;
    bool editing;      // the chosen row's value is being changed: it blinks
    const char *empty; // said by a list of no rows; NULL: "Nothing here"
} aka_look_list_t;

// A list, the chosen row large. A change of the selection slides if it may move.
void aka_look_rows(const aka_look_list_t *list);
// A message or a state.
void aka_look_notice(aka_look_icon_t icon, const char *title, const char *text);
// A question: the knob push is Yes, MX4 is No. The keys are the caller's.
void aka_look_confirm(const char *title, const char *text);
// Something that runs, `percent` of it done (0..100).
void aka_look_progress(const char *title, const char *hint, int percent);
// One letter over the whole screen, while a long list jumps from letter to
// letter. A list drawn after it stands at its row and does not slide there.
void aka_look_letter(const char *letter);
// Text entry: what is typed so far, and the letter to add, `selected` of the
// characters of `letters` (it goes round).
void aka_look_picker(const char *text, const char *letters, int selected);
// A short message over what is drawn. aka_ui_toast() shows one for a while.
void aka_look_toast(const char *text);
// `text` in lines that each fill the width of the box.
void aka_look_poster(int x, int y, int width, int height, const char *text);
