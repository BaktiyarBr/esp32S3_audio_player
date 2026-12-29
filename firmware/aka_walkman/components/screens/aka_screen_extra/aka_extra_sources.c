// `ui show sources`: where the sound can come from, one row for each network
// client. MPD and the internet radio have main menu entries of their own instead.
// Each row says whether that source is on, off, or not in the build (N/A).
// Select posts AKA_EVENT_SOURCE_SELECT; switching to it is the mode manager's
// work. Plain C, tested on the host.
#include <string.h>

#include "aka_extra_priv.h"
#include "aka_look.h"
#include "esp_log.h"

#define VISIBLE_ROWS 4
#define MENU_ORDER 50

static const char *TAG = "ui";

static const char *const LABELS[AKA_EXTRA_SOURCE_COUNT] = {
    [AKA_EXTRA_SOURCE_LOCAL] = "SD card",     [AKA_EXTRA_SOURCE_AIRPLAY] = "AirPlay",
    [AKA_EXTRA_SOURCE_USB] = "USB audio",     [AKA_EXTRA_SOURCE_LYRION] = "Lyrion",
    [AKA_EXTRA_SOURCE_SNAPCAST] = "Snapcast", [AKA_EXTRA_SOURCE_SPOTIFY] = "Spotify",
};

// The mode manager's name of each.
static const char *const MODES[AKA_EXTRA_SOURCE_COUNT] = {
    [AKA_EXTRA_SOURCE_LOCAL] = "local",
    [AKA_EXTRA_SOURCE_AIRPLAY] = "airplay",
    [AKA_EXTRA_SOURCE_USB] = "usb_dac",
    [AKA_EXTRA_SOURCE_LYRION] = "netclient:lyrion",
    [AKA_EXTRA_SOURCE_SNAPCAST] = "netclient:snapcast",
    [AKA_EXTRA_SOURCE_SPOTIFY] = "netclient:spotify",
};

static aka_list_t list; // keeps the selection between visits

static bool built(int source)
{
    return (aka_extra_port_sources() & (1u << source)) != 0;
}

static aka_look_row_t row(int index, void *ctx)
{
    (void)ctx;
    const char *value = !built(index)                                      ? "N/A"
                        : strcmp(aka_extra_port_mode(), MODES[index]) == 0 ? "On"
                                                                           : "Off";
    return (aka_look_row_t){.label = LABELS[index], .value = value};
}

static void draw(void)
{
    aka_look_rows(&(aka_look_list_t){
        .count = AKA_EXTRA_SOURCE_COUNT, .selected = list.selected, .row = row, .values = true});
}

static void choose(int source)
{
    if (!built(source)) {
        (void)aka_ui_toast("Not built in");
        return;
    }
    const char *mode = MODES[source];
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
