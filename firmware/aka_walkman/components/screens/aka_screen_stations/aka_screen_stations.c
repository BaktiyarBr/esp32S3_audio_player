// The screen "stations": the radio's list, favourites first. Plain C, tested on
// the host.
//
//   knob: turn  choose          MX2 / MX3  one up / down
//         push  play            hold       favourite on / off
#include <stdio.h>

#include "aka_look.h"
#include "aka_radio.h"
#include "aka_screen_stations_priv.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"

#define MENU_ORDER 25 // after the library and the queue
#define FAVOURITE_MARK "+" // the type has no star
#define ROW_BYTES (AKA_STREAM_NAME_MAX + 1) // the mark and the name

static const char *TAG = "stations";

// What the screen holds while it is shown; too large for the UI task's stack.
typedef struct {
    aka_station_t stations[AKA_RADIO_STATIONS_MAX];
    char rows[AKA_RADIO_STATIONS_MAX][ROW_BYTES];
    size_t index[AKA_RADIO_STATIONS_MAX]; // of each row, in the file
    size_t count;
} view_t;

// The list value holds the selection only; the kit draws the rows.
static const char *const NO_ITEMS[] = {""};

// The UI task's.
static view_t *view;
static aka_list_t list;

static void add_row(size_t station)
{
    const size_t row = view->count++;
    view->index[row] = station;
    snprintf(view->rows[row], ROW_BYTES, "%s%.*s",
             view->stations[station].favourite ? FAVOURITE_MARK : "", AKA_STREAM_NAME_MAX - 1,
             view->stations[station].name);
}

// Reads the card again and selects the row of station `keep`.
static void fill(size_t keep)
{
    const size_t found = aka_stations_load(aka_screen_stations_port_path(), view->stations,
                                           AKA_RADIO_STATIONS_MAX);
    view->count = 0;
    for (int favourite = 1; favourite >= 0; favourite--) {
        for (size_t i = 0; i < found; i++) {
            if (view->stations[i].favourite == (favourite != 0)) {
                add_row(i);
            }
        }
    }
    list = aka_list_init(NO_ITEMS, (int)view->count, 1, AKA_LCD_FONT_6X8);
    for (size_t row = 0; row < view->count; row++) {
        if (view->index[row] == keep) {
            list = aka_list_scroll(list, (int)row);
        }
    }
}

static void on_enter(void)
{
    view = aka_screen_stations_port_alloc(sizeof(*view));
    list = aka_list_init(NULL, 0, 1, AKA_LCD_FONT_6X8);
    if (view == NULL) {
        ESP_LOGE(TAG, "no memory");
        return;
    }
    const int playing = aka_radio_current();
    fill(playing >= 0 ? (size_t)playing : 0);
}

static void on_leave(void)
{
    aka_screen_stations_port_free(view);
    view = NULL;
}

static void play(size_t station)
{
    const esp_err_t err = aka_radio_play(station);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "play rc=%s", esp_err_to_name(err));
        (void)aka_ui_toast("Radio failed");
        return;
    }
    const esp_err_t shown = aka_ui_show("now");
    if (shown != ESP_OK) {
        ESP_LOGW(TAG, "screen rc=%s", esp_err_to_name(shown));
    }
}

static void toggle_favourite(size_t station)
{
    const bool favourite = !view->stations[station].favourite;
    const esp_err_t err = aka_stations_set_favourite(aka_screen_stations_port_path(), station,
                                                     favourite);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "favourite rc=%s", esp_err_to_name(err));
        (void)aka_ui_toast("Not saved");
    }
    fill(station);
    aka_ui_redraw();
}

static bool on_event(const aka_event_key_t *key)
{
    const int steps = aka_list_steps(key);
    if (steps != 0) {
        list = aka_list_scroll(list, steps);
        aka_ui_redraw();
        return true;
    }
    const int row = aka_list_selected(list);
    if (key->key != AKA_KEY_ENC || view == NULL || row < 0) {
        return false;
    }
    if (key->action == AKA_KEY_PUSH) {
        play(view->index[row]);
        return true;
    }
    if (key->action == AKA_KEY_LONG) {
        toggle_favourite(view->index[row]);
        return true;
    }
    return false;
}

static aka_look_row_t station_row(int index, void *ctx)
{
    (void)ctx;
    return (aka_look_row_t){.label = view->rows[index], .value = "LIVE"};
}

static void draw(void)
{
    if (view == NULL || view->count == 0) {
        aka_look_notice(AKA_LOOK_ICON_RADIO, "Radio", "No stations, use: radio add");
        return;
    }
    aka_look_rows(&(aka_look_list_t){
        .count = (int)view->count, .selected = aka_list_selected(list), .row = station_row});
}

static const aka_screen_ops_t STATIONS_OPS = {
    .on_enter = on_enter, .on_leave = on_leave, .on_event = on_event, .draw = draw};

AKA_SCREEN(stations, STATIONS_OPS);
AKA_MENU_ITEM("Radio", stations, MENU_ORDER);
