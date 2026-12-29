// Shared inside the looks' kit and with the rest of aka_ui. UI task only.
#pragma once

#include <stdint.h>

#include "aka_look.h"
#include "aka_ui.h"

#define AKA_LOOK_SLIDE_MS 32 // between the steps of an animation
#define AKA_LOOK_REEL_MS 66  // between two pictures of turning reels
#define AKA_LOOK_TITLE_BOX 74 // of a question's title, in pixels

// Called by the core: a new frame begins; another screen is shown, so that
// animations and scrolling start over.
void aka_look_frame_begin(void);
void aka_look_screen_changed(void);
// Of the above, the lists' part (aka_look_rows.c).
void aka_look_rows_restart(void);

// The main menu: a row of icons in Cassette, the names in Loud type.
void aka_look_menu(int count, int selected, const aka_menu_item_t *const *entries);
// How long a toast stays, so that a long one scrolls to its end.
uint32_t aka_look_toast_ms(const char *text);
// aka_look_toast() whose text scrolls from `start_ms` on.
void aka_look_toast_since(const char *text, uint32_t start_ms);

// Text in its place (aka_look.c). What does not fit scrolls.

// How far a text `width` wide is scrolled in a box `box` wide now.
int aka_look_scroll(const char *text, int width, int box);
// Mini or bold text from the left of a box.
void aka_look_mini_in(const char *text, int x, int y, int box, aka_ink_t ink);
void aka_look_bold_in(const char *text, int x, int y, int box, aka_ink_t ink);
// Centred in a box.
void aka_look_mini_centred(const char *text, int x, int y, int box, aka_ink_t ink);
void aka_look_bold_centred(const char *text, int x, int y, int box, aka_ink_t ink);
// Ending at `right`, at most `box` wide.
void aka_look_mini_right(const char *text, int right, int y, int box, aka_ink_t ink);
// aka_look_poster() with a choice of ink and of the most lines (0: by length).
void aka_look_poster_ink(const char *text, int x, int y, int width, int height, aka_ink_t ink,
                         int most);
// The whole screen in one ink: what a screen of the kit starts with.
void aka_look_fill(aka_ink_t ink);
