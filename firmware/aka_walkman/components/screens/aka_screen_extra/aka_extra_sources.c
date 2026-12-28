// `ui show sources`: where the sound can come from, one row for each network
// client. MPD and the internet radio have main menu entries of their own instead.
// Sources that the build does not have are greyed. Select posts
// AKA_EVENT_SOURCE_SELECT; switching to it is the mode manager's work. Plain C,
// tested on the host.
#include <stdio.h>

#include "aka_extra_priv.h"
#include "esp_log.h"

#define HEADER_Y 8
#define FIRST_ROW_Y 16
#define VISIBLE_ROWS 4 // what fits under the header; the list scrolls
#define ICON_X 1
#define LABEL_X 11
#define SCROLLBAR_X (AKA_LCD_WIDTH - 1)
// Left of the scrollbar a blank column, as in aka_list_draw().
#define ROW_WIDTH (AKA_LCD_WIDTH - 2)
#define MENU_ORDER 50

static const char *TAG = "ui";

typedef struct {
    aka_icon_t icon;
    const char *mode; // the mode manager's name for it
} source_t;

static const char *const LABELS[AKA_EXTRA_SOURCE_COUNT] = {
    [AKA_EXTRA_SOURCE_LOCAL] = "Local SD",    [AKA_EXTRA_SOURCE_AIRPLAY] = "AirPlay",
    [AKA_EXTRA_SOURCE_USB] = "USB",           [AKA_EXTRA_SOURCE_LYRION] = "Lyrion",
    [AKA_EXTRA_SOURCE_SNAPCAST] = "Snapcast", [AKA_EXTRA_SOURCE_SPOTIFY] = "Spotify",
};

static const source_t SOURCES[AKA_EXTRA_SOURCE_COUNT] = {
    [AKA_EXTRA_SOURCE_LOCAL] = {AKA_ICON_SD, "local"},
    [AKA_EXTRA_SOURCE_AIRPLAY] = {AKA_ICON_WIFI, "airplay"},
    [AKA_EXTRA_SOURCE_USB] = {AKA_ICON_USB, "usb_dac"},
    [AKA_EXTRA_SOURCE_LYRION] = {AKA_ICON_SPEAKER, "netclient:lyrion"},
    [AKA_EXTRA_SOURCE_SNAPCAST] = {AKA_ICON_SPEAKER, "netclient:snapcast"},
    [AKA_EXTRA_SOURCE_SPOTIFY] = {AKA_ICON_SPEAKER, "netclient:spotify"},
};

static aka_list_t list; // keeps the selection between visits

static bool built(int source)
{
    return (aka_extra_port_sources() & (1u << source)) != 0;
}

// Every fourth pixel off, staggered: faded, as far as one bit goes, and the
// thin strokes of the font can still be read.
static void grey_row(int y)
{
    for (int row = y; row < y + AKA_UI_ROW_PIXELS; row++) {
        for (int x = (row % 2) * 2; x < AKA_LCD_WIDTH; x += 4) {
            aka_lcd_pixel(x, row, false);
        }
    }
}

// The thumb follows the selection, as in aka_list_draw().
static void draw_scrollbar(void)
{
    const int height = VISIBLE_ROWS * AKA_UI_ROW_PIXELS;
    const int thumb = height * VISIBLE_ROWS / AKA_EXTRA_SOURCE_COUNT;
    const int top = (height - thumb) * list.selected / (AKA_EXTRA_SOURCE_COUNT - 1);
    aka_lcd_rect(SCROLLBAR_X, FIRST_ROW_Y + top, 1, thumb, AKA_LCD_FILLED, true);
}

static void draw(void)
{
    aka_ui_status_bar();
    aka_ui_header(HEADER_Y, "SOURCE", NULL);
    for (int row = 0; row < VISIBLE_ROWS; row++) {
        const int i = list.first + row;
        const int y = FIRST_ROW_Y + row * AKA_UI_ROW_PIXELS;
        aka_ui_icon(ICON_X, y, SOURCES[i].icon);
        aka_lcd_text(LABEL_X, y, AKA_LCD_FONT_6X8, LABELS[i]);
        if (!built(i)) {
            grey_row(y);
        }
        if (i == list.selected) {
            aka_lcd_invert_rect(0, y, ROW_WIDTH, AKA_UI_ROW_PIXELS);
        }
    }
    draw_scrollbar();
}

static void choose(int source)
{
    if (!built(source)) {
        (void)aka_ui_toast("Not built in");
        return;
    }
    const char *mode = SOURCES[source].mode;
    ESP_LOGI(TAG, "source select mode=%s", mode);
    // Closed first: what the event opens must not be what gets popped.
    (void)aka_ui_pop();
    aka_extra_port_post_source(mode);
}

static bool on_event(const aka_event_key_t *key)
{
    const int steps = aka_list_steps(key);
    if (steps != 0) {
        list = aka_list_scroll(list, steps);
        return true;
    }
    if (key->key == AKA_KEY_ENC && key->action == AKA_KEY_PUSH) {
        choose(list.selected);
        return true;
    }
    return false;
}

static void on_enter(void)
{
    if (list.count == 0) {
        list = aka_list_init(LABELS, AKA_EXTRA_SOURCE_COUNT, VISIBLE_ROWS, AKA_LCD_FONT_6X8);
    }
}

static const aka_screen_ops_t SOURCES_OPS = {
    .on_enter = on_enter,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(sources, SOURCES_OPS);
AKA_MENU_ITEM("Sources", sources, MENU_ORDER);
