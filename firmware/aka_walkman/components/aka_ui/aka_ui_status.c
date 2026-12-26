// The status bar and the header bar.
#include <stdio.h>

#include "aka_ui_priv.h"

#define ICON_PITCH (AKA_UI_ICON_PIXELS + 1)
#define SOURCE_GAP 2 // between the source icon and the others
#define PERCENT_FONT AKA_LCD_FONT_4X6
#define PERCENT_Y 1
#define PERCENT_CHARS 4 // "100%"
#define PERCENT_X (AKA_LCD_WIDTH - PERCENT_CHARS * 4)
#define BATTERY_X (PERCENT_X - ICON_PITCH)
#define HEADER_FONT AKA_LCD_FONT_6X8
#define HEADER_COLUMNS (AKA_LCD_WIDTH / 6)

// The order from the left; an icon that no longer fits is left out.
static const aka_icon_t ORDER[] = {
    AKA_ICON_WIFI,    AKA_ICON_BLUETOOTH, AKA_ICON_SD,    AKA_ICON_USB,     AKA_ICON_LOCK,
    AKA_ICON_REPEAT,  AKA_ICON_SHUFFLE,   AKA_ICON_PLAY,  AKA_ICON_PAUSE,   AKA_ICON_SPEAKER,
    AKA_ICON_FOLDER,  AKA_ICON_NOTE,      AKA_ICON_BATTERY,
};

_Static_assert(sizeof(ORDER) / sizeof(ORDER[0]) == AKA_ICON_COUNT, "every icon has a place");

static void draw_percent(int percent)
{
    char text[PERCENT_CHARS + 1] = "--%";
    if (percent >= 0 && percent <= 100) {
        snprintf(text, sizeof(text), "%d%%", percent);
    }
    const int x = AKA_LCD_WIDTH - aka_ui_chars(text) * aka_ui_cell_width(PERCENT_FONT);
    aka_lcd_text(x, PERCENT_Y, PERCENT_FONT, text);
}

void aka_ui_status_draw(const aka_ui_status_t *status)
{
    aka_ui_icon(0, 0, status->source);
    int x = AKA_UI_ICON_PIXELS + SOURCE_GAP;
    for (size_t i = 0; i < AKA_ICON_COUNT; i++) {
        const aka_icon_t icon = ORDER[i];
        if (!(status->icons & (1u << icon)) || icon == status->source) {
            continue;
        }
        if (x + AKA_UI_ICON_PIXELS >= BATTERY_X) {
            break;
        }
        aka_ui_icon(x, 0, icon);
        x += ICON_PITCH;
    }
    aka_ui_icon_battery(BATTERY_X, 0, status->battery_percent, status->charging);
    draw_percent(status->battery_percent);
}

void aka_ui_status_bar(void)
{
    const aka_ui_status_t status = aka_ui_status_now();
    aka_ui_status_draw(&status);
}

void aka_ui_header(int y, const char *title, const char *right)
{
    const int cell = aka_ui_cell_width(HEADER_FONT);
    int right_chars = right != NULL ? aka_ui_chars(right) : 0;
    right_chars = right_chars > HEADER_COLUMNS ? HEADER_COLUMNS : right_chars;
    // A space between the two.
    const int title_chars = right_chars > 0 ? HEADER_COLUMNS - right_chars - 1 : HEADER_COLUMNS;

    aka_lcd_rect(0, y, AKA_LCD_WIDTH, AKA_UI_ROW_PIXELS, AKA_LCD_FILLED, false);
    if (title != NULL && title_chars > 0) {
        aka_ui_text_box(0, y, title_chars * cell, HEADER_FONT, title, 0);
    }
    if (right_chars > 0) {
        aka_ui_text_box(AKA_LCD_WIDTH - right_chars * cell, y, right_chars * cell, HEADER_FONT,
                        right, 0);
    }
    aka_lcd_invert_rect(0, y, AKA_LCD_WIDTH, AKA_UI_ROW_PIXELS);
}
