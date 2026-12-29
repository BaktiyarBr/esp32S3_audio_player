// The cassette of the Cassette look, as `shell` in design/lcd/looks.js draws it:
// the label box at the top and the window with both tape packs. The hubs'
// spokes and the size of the packs come from constant tables.
//
// For a screen's draw callback only. A component that uses it lists
// aka_screen_extra in its PRIV_REQUIRES.
#pragma once

#include <stdint.h>

#define AKA_TAPE_WHOLE 1000 // `done` of a tape that is all on the right reel
// Where the two lines of the label go, both `AKA_TAPE_LABEL_WIDTH` wide: the
// title in bold type, the line below it in mini type.
#define AKA_TAPE_LABEL_X 6
#define AKA_TAPE_TITLE_Y 5
#define AKA_TAPE_HINT_Y 14
#define AKA_TAPE_LABEL_WIDTH 72

// Draws the whole screen but the label's text, which the caller puts on top.
// `done` of AKA_TAPE_WHOLE is the part of the tape on the right reel, and
// `turned_ms` how long the reels have turned.
void aka_tape_draw(int done, uint32_t turned_ms);
