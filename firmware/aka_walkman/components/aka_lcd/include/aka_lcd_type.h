// The type and shapes of the screen looks, as design/lcd/lcd.js draws them: a
// 7 pixel bold face that stretches to any size, a 5 pixel mini face, and a few
// shapes. Like the functions of aka_lcd.h they draw into the framebuffer only;
// unlike them they leave the pixels around a letter as they are, and they stay
// inside the clip area.
//
// Text is UTF-8 and is shown in capitals. An accented Latin or Cyrillic letter
// is its base letter with a mark above or below, which reaches 2 pixels past
// the line. A character that neither face has is drawn as a box.
#pragma once

#include <stdbool.h>

#include "aka_lcd.h"

#define AKA_TYPE_MINI_HEIGHT 5
#define AKA_TYPE_BOLD_HEIGHT 7
#define AKA_TYPE_MARK_HEIGHT 2 // of a mark, past the line

typedef enum {
    AKA_INK_CLEAR,
    AKA_INK_DARK,
    AKA_INK_FLIP,
} aka_ink_t;

typedef struct {
    int x;
    int y;
    int width;
    int height;
} aka_area_t;

// Nothing is drawn outside the clip area by the functions of this header, until
// it is set again. Returns the area that was in force, to restore it.
aka_area_t aka_type_clip(aka_area_t area);
// The whole screen again.
void aka_type_no_clip(void);

// Shapes

void aka_type_rect(int x, int y, int width, int height, aka_ink_t ink);
// A filled rectangle with its four corner pixels left out.
void aka_type_box(int x, int y, int width, int height, aka_ink_t ink);
// A dithered rectangle: `level` of 16 pixels take the ink.
void aka_type_shade(int x, int y, int width, int height, int level, aka_ink_t ink);
void aka_type_line(float x0, float y0, float x1, float y1, aka_ink_t ink);
// The pixels within `radius` of the centre.
void aka_type_disc(float cx, float cy, float radius, aka_ink_t ink);

// Text

// The top left corner of the line is at (x, y).
void aka_type_mini(const char *text, int x, int y, aka_ink_t ink);
void aka_type_bold(const char *text, int x, int y, aka_ink_t ink);
// Pixels the text takes on one line; 0 for an empty one.
int aka_type_mini_width(const char *text);
int aka_type_bold_width(const char *text);

// How stretched type differs from the plain case; all zeros is the plain case.
typedef struct {
    int max; // times a stroke may be thickened; 0: 4
    bool top; // shorter letters hang from the top, not stand on the bottom
    // The height of letter `index` of `count` as a part of the box, 0..1; NULL:
    // all of them fill it.
    float (*grow)(int index, int count, void *ctx);
    void *ctx;
} aka_stretch_t;

// Bold type set exactly `width` wide and `height` high, as heavy as fits. A text
// that is wider than `width` at its plainest is drawn that wide. `how` may be
// NULL.
void aka_type_stretch(const char *text, int x, int y, int width, int height, aka_ink_t ink,
                      const aka_stretch_t *how);
