// `ui show sources`: where the sound can come from. Sources that the build does
// not have are greyed. Select posts AKA_EVENT_SOURCE_SELECT; switching to it is
// the mode manager's work. Plain C, tested on the host.
#include <stdio.h>

#include "aka_extra_priv.h"
#include "esp_log.h"

#define HEADER_Y 8
#define FIRST_ROW_Y 16
#define ICON_X 1
#define LABEL_X 11
#define MENU_ORDER 50

static const char *TAG = "ui";

typedef struct {
    aka_icon_t icon;
    const char *mode; // the mode manager's name for it
} source_t;

static const char *const LABELS[AKA_EXTRA_SOURCE_COUNT] = {
    [AKA_EXTRA_SOURCE_LOCAL] = "Local SD",
    [AKA_EXTRA_SOURCE_AIRPLAY] = "AirPlay",
    [AKA_EXTRA_SOURCE_USB] = "USB",
    [AKA_EXTRA_SOURCE_NETWORK] = "Network",
};

static const source_t SOURCES[AKA_EXTRA_SOURCE_COUNT] = {
    [AKA_EXTRA_SOURCE_LOCAL] = {AKA_ICON_SD, "local"},
    [AKA_EXTRA_SOURCE_AIRPLAY] = {AKA_ICON_WIFI, "airplay"},
    [AKA_EXTRA_SOURCE_USB] = {AKA_ICON_USB, "usb_dac"},
    [AKA_EXTRA_SOURCE_NETWORK] = {AKA_ICON_SPEAKER, NULL}, // the client that is built in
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

static void draw(void)
{
    aka_ui_status_bar();
    aka_ui_header(HEADER_Y, "SOURCE", NULL);
    for (int i = 0; i < AKA_EXTRA_SOURCE_COUNT; i++) {
        const int y = FIRST_ROW_Y + i * AKA_UI_ROW_PIXELS;
        aka_ui_icon(ICON_X, y, SOURCES[i].icon);
        aka_lcd_text(LABEL_X, y, AKA_LCD_FONT_6X8, LABELS[i]);
        if (!built(i)) {
            grey_row(y);
        }
        if (i == list.selected) {
            aka_lcd_invert_rect(0, y, AKA_LCD_WIDTH, AKA_UI_ROW_PIXELS);
        }
    }
}

static void choose(int source)
{
    if (!built(source)) {
        (void)aka_ui_toast("Not built in");
        return;
    }
    const char *mode = source == AKA_EXTRA_SOURCE_NETWORK ? aka_extra_port_network_mode()
                                                          : SOURCES[source].mode;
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
        list = aka_list_init(LABELS, AKA_EXTRA_SOURCE_COUNT, AKA_EXTRA_SOURCE_COUNT,
                             AKA_LCD_FONT_6X8);
    }
}

static const aka_screen_ops_t SOURCES_OPS = {
    .on_enter = on_enter,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(sources, SOURCES_OPS);
AKA_MENU_ITEM("Sources", sources, MENU_ORDER);
