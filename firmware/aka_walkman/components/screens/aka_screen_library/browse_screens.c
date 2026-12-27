// The screens: the library menu and one per list. "ui show <name>" opens any of
// them; the main menu has the library and the queue.
#include <stdio.h>

#include "browse_view.h"
#include "esp_log.h"

#define ROWS 5 // below the header
#define LIBRARY_ORDER 10
#define QUEUE_ORDER 20

static const char *TAG = "browse";

// ---- the library menu ----

static const char *const ENTRIES[] = {"Folders", "Artists",   "Albums",     "Genres",
                                      "Tracks",  "Playlists", "Favourites", "Search"};
static const char *const SCREENS[] = {"folders", "artists",   "albums",     "genres",
                                      "tracks",  "playlists", "favourites", "search"};
#define ENTRY_COUNT ((int)(sizeof(ENTRIES) / sizeof(ENTRIES[0])))
_Static_assert(sizeof(SCREENS) == sizeof(ENTRIES), "a screen for every entry");

static aka_list_t menu;

static void library_enter(void)
{
    if (menu.count == 0) { // coming back keeps the selection
        menu = aka_list_init(ENTRIES, ENTRY_COUNT, ROWS, AKA_LCD_FONT_6X8);
    }
}

static bool library_event(const aka_event_key_t *key)
{
    const int steps = aka_list_steps(key);
    if (steps != 0) {
        menu = aka_list_scroll(menu, steps);
        return true;
    }
    if (key->key != AKA_KEY_ENC || key->action != AKA_KEY_PUSH) {
        return false;
    }
    const esp_err_t err = aka_ui_push(SCREENS[menu.selected]);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "screen=%s rc=%s", SCREENS[menu.selected], esp_err_to_name(err));
    }
    return true;
}

static void library_draw(void)
{
    char counter[24];
    snprintf(counter, sizeof(counter), "%d/%d", menu.selected + 1, menu.count);
    aka_ui_header(0, "LIBRARY", counter);
    aka_list_draw(menu, AKA_UI_ROW_PIXELS);
}

static const aka_screen_ops_t LIBRARY_OPS = {
    .on_enter = library_enter,
    .on_event = library_event,
    .draw = library_draw,
};

AKA_SCREEN(library, LIBRARY_OPS);

// ---- the lists ----

#define BROWSE_SCREEN(name_, type_, kind_)                          \
    static void name_##_enter(void)                                 \
    {                                                               \
        aka_browse_view_open((type_), (kind_));                     \
    }                                                               \
    static const aka_screen_ops_t name_##_ops = {                   \
        .on_enter = name_##_enter,                                  \
        .on_event = aka_browse_on_event,                            \
        .draw = aka_browse_view_draw,                               \
    };                                                              \
    AKA_SCREEN(name_, name_##_ops)

BROWSE_SCREEN(folders, AKA_BROWSE_LIST, AKA_BROWSE_FOLDER);
BROWSE_SCREEN(artists, AKA_BROWSE_LIST, AKA_BROWSE_ARTISTS);
BROWSE_SCREEN(albums, AKA_BROWSE_LIST, AKA_BROWSE_ALBUMS);
BROWSE_SCREEN(genres, AKA_BROWSE_LIST, AKA_BROWSE_GENRES);
BROWSE_SCREEN(tracks, AKA_BROWSE_LIST, AKA_BROWSE_TRACKS);
BROWSE_SCREEN(playlists, AKA_BROWSE_LIST, AKA_BROWSE_PLAYLISTS);
BROWSE_SCREEN(favourites, AKA_BROWSE_LIST, AKA_BROWSE_FAVOURITES);
BROWSE_SCREEN(search, AKA_BROWSE_PICKER, AKA_BROWSE_SEARCH);
BROWSE_SCREEN(queue, AKA_BROWSE_LIST, AKA_BROWSE_QUEUE);

AKA_MENU_ITEM("Library", library, LIBRARY_ORDER);
AKA_MENU_ITEM("Queue", queue, QUEUE_ORDER);
