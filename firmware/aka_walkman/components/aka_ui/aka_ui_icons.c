// The 8 x 8 icon set, one byte per row, the leftmost pixel in the highest bit.
// The bottom row stays blank, so that an icon does not run into the row below.
#include "aka_ui_priv.h"

#define ICON_ROWS AKA_UI_ICON_PIXELS

// The battery: a body with a tip and the fill inside it.
#define BATTERY_FILL_FIRST_ROW 3
#define BATTERY_FILL_ROWS 3
#define BATTERY_FILL_STEPS 4
#define BATTERY_FILL_LEFT 0x40u // the first pixel inside the frame
// The charging picture's battery.
#define CHARGE_FILL_STEPS 5
#define CHARGE_FILL_BOTTOM_ROW 6
#define CHARGE_FILL_PIXELS 0x06u

static const uint8_t ICONS[AKA_ICON_COUNT][ICON_ROWS] = {
    [AKA_ICON_PLAY] = {0x40, 0x60, 0x70, 0x78, 0x70, 0x60, 0x40, 0x00},
    [AKA_ICON_PAUSE] = {0x00, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x00},
    [AKA_ICON_BATTERY] = {0x00, 0x00, 0xFC, 0xFE, 0xFE, 0xFE, 0xFC, 0x00},
    [AKA_ICON_BLUETOOTH] = {0x10, 0x58, 0x34, 0x18, 0x34, 0x58, 0x10, 0x00},
    [AKA_ICON_WIFI] = {0x00, 0x7C, 0x82, 0x38, 0x44, 0x00, 0x10, 0x00},
    [AKA_ICON_SD] = {0x3E, 0x6A, 0xEA, 0xFE, 0x82, 0x82, 0xFE, 0x00},
    [AKA_ICON_USB] = {0x10, 0x38, 0x10, 0x54, 0x38, 0x10, 0x38, 0x00},
    [AKA_ICON_REPEAT] = {0x04, 0x7E, 0x85, 0x81, 0xA1, 0x7E, 0x20, 0x00},
    [AKA_ICON_SHUFFLE] = {0x02, 0xC7, 0x2A, 0x10, 0x2A, 0xC7, 0x02, 0x00},
    [AKA_ICON_LOCK] = {0x38, 0x44, 0x44, 0xFE, 0xEE, 0xEE, 0xFE, 0x00},
    [AKA_ICON_SPEAKER] = {0x10, 0x31, 0xF5, 0xF5, 0xF5, 0x31, 0x10, 0x00},
    [AKA_ICON_FOLDER] = {0x00, 0x70, 0x88, 0xFE, 0x82, 0x82, 0xFE, 0x00},
    [AKA_ICON_NOTE] = {0x1E, 0x1E, 0x12, 0x12, 0x72, 0xF6, 0x60, 0x00},
};

void aka_ui_icon(int x, int y, aka_icon_t icon)
{
    if ((unsigned)icon >= AKA_ICON_COUNT) {
        return;
    }
    aka_lcd_bitmap(x, y, AKA_UI_ICON_PIXELS, ICON_ROWS, ICONS[icon]);
}

// Steps of the fill, 0..`steps`; anything charged shows at least one.
static int fill_steps(int percent, int steps)
{
    if (percent <= 0) {
        return 0;
    }
    const int bounded = percent < 100 ? percent : 100;
    return (bounded * steps + 99) / 100;
}

// Lying down, the tip at the right, filled from the left.
static void draw_battery(int x, int y, int percent)
{
    uint8_t bits[ICON_ROWS] = {0x00, 0x00, 0xFC, 0x86, 0x86, 0x86, 0xFC, 0x00};
    const int steps = fill_steps(percent, BATTERY_FILL_STEPS);
    uint8_t fill = 0;
    for (int i = 0; i < steps; i++) {
        fill |= (uint8_t)(BATTERY_FILL_LEFT >> i);
    }
    for (int row = BATTERY_FILL_FIRST_ROW; row < BATTERY_FILL_FIRST_ROW + BATTERY_FILL_ROWS;
         row++) {
        bits[row] |= fill;
    }
    aka_lcd_bitmap(x, y, AKA_UI_ICON_PIXELS, ICON_ROWS, bits);
}

// A bolt beside a standing battery that fills from the bottom: there is no room
// for a bolt inside the lying one.
static void draw_charging(int x, int y, int percent)
{
    uint8_t bits[ICON_ROWS] = {0x06, 0x2F, 0x49, 0xE9, 0x49, 0x89, 0x09, 0x0F};
    const int steps = fill_steps(percent, CHARGE_FILL_STEPS);
    for (int i = 0; i < steps; i++) {
        bits[CHARGE_FILL_BOTTOM_ROW - i] |= CHARGE_FILL_PIXELS;
    }
    aka_lcd_bitmap(x, y, AKA_UI_ICON_PIXELS, ICON_ROWS, bits);
}

void aka_ui_icon_battery(int x, int y, int percent, bool charging)
{
    if (charging) {
        draw_charging(x, y, percent);
    } else {
        draw_battery(x, y, percent);
    }
}
