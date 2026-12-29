// The small pictures of now playing, as in design/lcd/icons.js: where the sound
// comes from, the lock, the lying battery, playing or paused, and the cover.
// Plain C, tested on the host.
#include <string.h>

#include "aka_lcd.h"
#include "aka_look.h"
#include "aka_np_priv.h"
#include "aka_power.h"

#define MARK_WIDTH 5
#define MARK_HEIGHT 7
#define BATTERY_CELLS 6 // pixels of a full one
#define PERCENT_FULL 100
#define COVER_SIDE AKA_TAGS_COVER_SIDE

// The session names of the sources that are no network client.
#define SOURCE_LOCAL "local"
#define SOURCE_USB "usb_dac"
#define SOURCE_PHONE "PHONE"

// Rows of each mark, the leftmost pixel in bit 4. The mock-up has no USB one.
static const uint8_t MARKS[][MARK_HEIGHT] = {
    [AKA_NP_MARK_BLUETOOTH] = {0x04, 0x16, 0x0E, 0x04, 0x0E, 0x16, 0x04},
    [AKA_NP_MARK_WIFI] = {0x0E, 0x11, 0x04, 0x0A, 0x00, 0x04, 0x00},
    [AKA_NP_MARK_SD] = {0x0F, 0x15, 0x1F, 0x11, 0x11, 0x11, 0x1F},
    [AKA_NP_MARK_USB] = {0x04, 0x0E, 0x05, 0x15, 0x0E, 0x04, 0x0E},
    [AKA_NP_MARK_LOCK] = {0x0E, 0x11, 0x11, 0x1F, 0x1B, 0x1B, 0x1F},
};

aka_np_mark_t aka_np_source_mark(const char *source)
{
    if (strcmp(source, SOURCE_LOCAL) == 0) {
        return AKA_NP_MARK_SD;
    }
    if (strcmp(source, SOURCE_USB) == 0) {
        return AKA_NP_MARK_USB;
    }
    return strcmp(source, SOURCE_PHONE) == 0 ? AKA_NP_MARK_BLUETOOTH : AKA_NP_MARK_WIFI;
}

void aka_np_mark(aka_np_mark_t mark, int x, int y, aka_ink_t ink)
{
    if (mark == AKA_NP_MARK_NONE) {
        return;
    }
    for (int row = 0; row < MARK_HEIGHT; row++) {
        for (int column = 0; column < MARK_WIDTH; column++) {
            if (MARKS[mark][row] & (1u << (MARK_WIDTH - 1 - column))) {
                aka_type_rect(x + column, y + row, 1, 1, ink);
            }
        }
    }
}

void aka_np_battery_lying(int x, int y, int percent, aka_ink_t ink)
{
    const aka_ink_t paper = ink == AKA_INK_DARK ? AKA_INK_CLEAR : AKA_INK_DARK;
    aka_type_rect(x, y, 8, 5, ink);
    aka_type_rect(x + 1, y + 1, BATTERY_CELLS, 3, paper);
    aka_type_rect(x + 8, y + 1, 1, 3, ink);
    if (percent != AKA_SOC_UNKNOWN) {
        const int cells = (percent * BATTERY_CELLS + PERCENT_FULL - 1) / PERCENT_FULL;
        aka_type_rect(x + 1, y + 1, cells, 3, ink);
    }
}

void aka_np_transport(bool playing, int x, int y, aka_ink_t ink)
{
    if (playing) {
        for (int i = 0; i < 3; i++) {
            aka_type_rect(x + i, y + i, 1, 5 - 2 * i, ink);
        }
        return;
    }
    aka_type_rect(x, y, 1, 5, ink);
    aka_type_rect(x + 2, y, 1, 5, ink);
}

void aka_np_cover(const uint8_t *cover, int x, int y)
{
    if (cover != NULL) {
        aka_lcd_bitmap(x, y, COVER_SIDE, COVER_SIDE, cover);
        return;
    }
    const int middle = (COVER_SIDE - AKA_LOOK_ICON_PIXELS) / 2;
    aka_type_rect(x, y, COVER_SIDE, COVER_SIDE, AKA_INK_CLEAR);
    aka_look_icon(x + middle, y + middle, AKA_LOOK_ICON_LIBRARY, AKA_INK_DARK);
}
