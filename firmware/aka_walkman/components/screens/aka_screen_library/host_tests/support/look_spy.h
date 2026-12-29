// Records what a screen hands to the looks' kit and writes with the type, on a
// host test that runs the real UI. The calls go on to the kit, so the picture
// is the real one. A test adds it with include() of look_spy.cmake.
#pragma once

#include <stdbool.h>

#include "aka_look.h"

#define LOOK_SPY_ROWS_MAX 256
#define LOOK_SPY_ROW_BYTES 160
#define LOOK_SPY_TEXT_BYTES 512
#define LOOK_SPY_DRAWN_BYTES 2048

typedef enum {
    LOOK_SPY_NOTHING, // the frame used no screen of the kit
    LOOK_SPY_ROWS,
    LOOK_SPY_NOTICE,
    LOOK_SPY_CONFIRM,
    LOOK_SPY_PROGRESS,
    LOOK_SPY_PICKER,
    LOOK_SPY_LETTER, // of a long list; it is in `text`
} look_spy_kind_t;

// Of the last frame that was drawn.
typedef struct {
    look_spy_kind_t kind; // the last screen of the kit that was drawn
    // of a list
    int count;
    int selected;
    bool values;
    bool editing;
    char labels[LOOK_SPY_ROWS_MAX][LOOK_SPY_ROW_BYTES];
    char row_values[LOOK_SPY_ROWS_MAX][LOOK_SPY_ROW_BYTES];
    // of a notice, question, progress (title, hint) or picker (typed text)
    char title[LOOK_SPY_TEXT_BYTES];
    char text[LOOK_SPY_TEXT_BYTES];
    aka_look_icon_t icon;
    int percent;
    int letter; // of the picker
    // every text written with the type, and every poster, each with a '|' after
    char drawn[LOOK_SPY_DRAWN_BYTES];
} look_spy_t;

extern look_spy_t look_spy;

// The message that was shown over the screen, "" if none.
const char *look_spy_toast(void);
// Whether `text` was written as a whole in the last frame.
bool look_spy_drew(const char *text);
// "label" or "label=value" of row `index` of the last list; "" outside it.
const char *look_spy_row(int index);
