// The levels of the sound that plays, in the 12 bands of the visualizer, for a
// screen that moves with the music. Both functions are for the UI task only,
// which is where screen callbacks run.
//
// A component that uses it lists aka_screen_extra in its PRIV_REQUIRES.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define AKA_BANDS_COUNT 12
#define AKA_BANDS_FULL 100 // the level of a full bar

// Whether the sound is analysed for the caller. It costs time: ask only while
// the levels are seen. Asking again for the same does nothing. There is one
// caller, the now-playing screen.
void aka_bands_listen(bool on);
// The level of each band now, 0..AKA_BANDS_FULL, low to high; all 0 without
// sound and right after aka_bands_listen(true).
void aka_bands_levels(uint8_t levels[AKA_BANDS_COUNT]);
