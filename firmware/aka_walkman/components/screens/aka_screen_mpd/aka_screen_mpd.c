// The screen "mpd": the server's library, artists, their albums, their tracks.
// Plain C, tested on the host.
//
//   knob: turn  choose          MX2 / MX3  one up / down
//         push  open / play     MX4        one level up
//         hold  add the track to the queue
#include <stdio.h>
#include <string.h>

#include "aka_look.h"
#include "aka_mpd.h"
#include "aka_screen_mpd_priv.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"

#define MENU_ORDER 26 // after the radio
#define LEVELS 3 // artists, albums, tracks
#define ITEMS_MAX (AKA_MPD_PAGE + 2) // and the rows to the pages around
#define BEFORE_ROW "Previous" // the type has no angle brackets
#define AFTER_ROW "More..."
#define NAMELESS "(unknown)"
#define PAGE_TEXT_BYTES 16

static const char *TAG = "mpd_screen";

typedef struct {
    aka_mpd_query_t query;
    int row; // the selected one when it was left
} level_t;

// Kept from the first visit on, so that the screen comes back where it was.
typedef struct {
    level_t levels[LEVELS];
    int depth;
} place_t;

// What the screen holds while it is shown.
typedef struct {
    aka_mpd_page_t page;
    const char *items[ITEMS_MAX];
    uint32_t ticket;
    enum { WAITING, SHOWN, FAILED } state;
} shown_t;

// The UI task's.
static place_t *place;
static shown_t *shown;
static aka_list_t list;

static level_t *level(void)
{
    return &place->levels[place->depth];
}

// Rows before the first entry: the one to the page before.
static int lead(void)
{
    return shown->page.offset > 0 ? 1 : 0;
}

static void request(void)
{
    shown->state = WAITING;
    list = aka_list_init(NULL, 0, 1, AKA_LCD_FONT_6X8);
    const esp_err_t err = aka_mpd_browse(&level()->query, &shown->ticket);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "browse rc=%s", esp_err_to_name(err));
        shown->state = FAILED;
    }
    aka_ui_redraw();
}

static void build_rows(void)
{
    const aka_mpd_page_t *page = &shown->page;
    int count = 0;
    if (page->offset > 0) {
        shown->items[count++] = BEFORE_ROW;
    }
    for (unsigned i = 0; i < page->count; i++) {
        const char *name = page->entries[i].name;
        shown->items[count++] = name[0] != '\0' ? name : NAMELESS;
    }
    if (page->more) {
        shown->items[count++] = AFTER_ROW;
    }
    list = aka_list_init(shown->items, count, 1, AKA_LCD_FONT_6X8);
    list = aka_list_scroll(list, level()->row);
}

// Takes the answer once it is there.
static void take_answer(void)
{
    if (shown->state != WAITING) {
        return;
    }
    const esp_err_t err = aka_mpd_page(shown->ticket, &shown->page);
    if (err == ESP_OK) {
        shown->state = SHOWN;
        build_rows();
    } else if (err != ESP_ERR_TIMEOUT) {
        shown->state = FAILED;
    }
}

static void on_enter(void)
{
    if (place == NULL) {
        place = aka_screen_mpd_port_alloc(sizeof(*place));
        if (place != NULL) {
            memset(place, 0, sizeof(*place));
            place->levels[0].query.kind = AKA_MPD_ARTISTS;
        }
    }
    shown = place != NULL ? aka_screen_mpd_port_alloc(sizeof(*shown)) : NULL;
    if (shown == NULL) {
        ESP_LOGE(TAG, "no memory");
        return;
    }
    memset(shown, 0, sizeof(*shown));
    request();
}

static void remember_row(void)
{
    if (shown != NULL && shown->state == SHOWN) {
        level()->row = aka_list_selected(list);
    }
}

static void on_leave(void)
{
    remember_row();
    aka_screen_mpd_port_free(shown);
    shown = NULL;
}

static void turn_page(int by)
{
    aka_mpd_query_t *query = &level()->query;
    query->offset = by > 0 ? query->offset + AKA_MPD_PAGE
                           : (query->offset > AKA_MPD_PAGE ? query->offset - AKA_MPD_PAGE : 0);
    level()->row = query->offset > 0 ? 1 : 0; // on the first entry
    request();
}

// Down into an artist's albums or an album's tracks.
static void open_level(const char *name)
{
    remember_row();
    const level_t *above = level();
    level_t *below = &place->levels[place->depth + 1];
    *below = (level_t){.query = above->query};
    below->query.offset = 0;
    if (above->query.kind == AKA_MPD_ARTISTS) {
        below->query.kind = AKA_MPD_ALBUMS;
        snprintf(below->query.artist, sizeof(below->query.artist), "%s", name);
    } else {
        below->query.kind = AKA_MPD_TRACKS;
        snprintf(below->query.album, sizeof(below->query.album), "%s", name);
    }
    place->depth++;
    request();
}

static void up_level(void)
{
    place->depth--;
    request();
}

static void play(unsigned entry)
{
    const esp_err_t err = aka_mpd_play_album(&level()->query, level()->query.offset + entry);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "play rc=%s", esp_err_to_name(err));
        (void)aka_ui_toast("MPD failed");
        return;
    }
    remember_row();
    const esp_err_t screen = aka_ui_show("now");
    if (screen != ESP_OK) {
        ESP_LOGW(TAG, "screen rc=%s", esp_err_to_name(screen));
    }
}

static void add(const aka_mpd_entry_t *entry)
{
    const esp_err_t err = aka_mpd_add(entry->uri);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "add rc=%s", esp_err_to_name(err));
    }
    (void)aka_ui_toast(err == ESP_OK ? "Added to queue" : "Not added");
}

// The knob on a row: -1 and `count` are the rows to the pages around.
static bool knob(const aka_event_key_t *key, int entry)
{
    const bool tracks = level()->query.kind == AKA_MPD_TRACKS;
    const bool there = entry >= 0 && entry < (int)shown->page.count;
    if (key->action == AKA_KEY_PUSH) {
        if (!there) {
            turn_page(entry < 0 ? -1 : 1);
        } else if (tracks) {
            play((unsigned)entry);
        } else {
            open_level(shown->page.entries[entry].name);
        }
        return true;
    }
    if (key->action == AKA_KEY_LONG && tracks && there) {
        add(&shown->page.entries[entry]);
        return true;
    }
    return false;
}

static bool on_event(const aka_event_key_t *key)
{
    if (shown == NULL) {
        return false;
    }
    take_answer();
    if (key->key == AKA_KEY_MX4 && key->action == AKA_KEY_RELEASE && place->depth > 0) {
        up_level();
        return true;
    }
    if (shown->state != SHOWN) {
        if (shown->state == FAILED && key->key == AKA_KEY_ENC && key->action == AKA_KEY_PUSH) {
            request();
            return true;
        }
        return false;
    }
    const int steps = aka_list_steps(key);
    if (steps != 0) {
        list = aka_list_scroll(list, steps);
        aka_ui_redraw();
        return true;
    }
    const int row = aka_list_selected(list);
    return key->key == AKA_KEY_ENC && row >= 0 && knob(key, row - lead());
}

// The rows to the pages around say which page this is.
static aka_look_row_t mpd_row(int index, void *ctx)
{
    const char *number = ctx;
    const bool around = (index < lead()) || (shown->page.more && index == list.count - 1);
    return (aka_look_row_t){.label = shown->items[index], .value = around ? number : ""};
}

static void notice(const char *title, const char *text)
{
    aka_look_notice(AKA_LOOK_ICON_MPD, title, text);
}

static void draw(void)
{
    static const char *const NAMES[LEVELS] = {"MPD artists", "MPD albums", "MPD tracks"};
    if (shown == NULL) {
        notice("MPD", "No memory");
        return;
    }
    take_answer();
    const char *name = NAMES[place->depth];
    if (shown->state == WAITING) {
        notice(name, "Loading...");
    } else if (shown->state == FAILED) {
        notice(name, "No answer - push: retry");
    } else if (list.count == 0) {
        notice(name, "Nothing here");
    } else {
        char number[PAGE_TEXT_BYTES] = "";
        if (level()->query.offset > 0) {
            snprintf(number, sizeof(number), "Page %u", level()->query.offset / AKA_MPD_PAGE + 1);
        }
        aka_look_rows(&(aka_look_list_t){.count = list.count,
                                         .selected = aka_list_selected(list),
                                         .row = mpd_row,
                                         .ctx = number,
                                         .values = true});
    }
}

static const aka_screen_ops_t MPD_OPS = {
    .on_enter = on_enter, .on_leave = on_leave, .on_event = on_event, .draw = draw};

AKA_SCREEN(mpd, MPD_OPS);
AKA_MENU_ITEM("MPD", mpd, MENU_ORDER);
