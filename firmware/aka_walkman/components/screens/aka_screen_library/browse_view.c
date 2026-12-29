// The level stack and the page of rows at hand (browse_draw.c draws them).
// Lists are read when a key asks. A screen that opens reads in its first draw,
// which runs far higher up the UI task's small stack than on_enter does.
#include <string.h>

#include "aka_queue.h"
#include "browse_port.h"
#include "browse_view.h"

// The rows the kit may draw before and after the chosen one.
#define ROWS_BEFORE 3
#define ROWS_AFTER 4
// Read with a page on the side one comes from, so that a turn back needs no read.
#define KEPT_BEHIND 10

typedef struct {
    bool started;
    aka_browse_level_type_t root_type;
    aka_browse_kind_t root_kind;
    int depth;
    aka_browse_level_t *levels; // AKA_BROWSE_LEVELS of them
    // The rows [offset, offset + count) of the list on top, if `loaded`.
    aka_library_item_t *rows; // AKA_LIBRARY_PAGE of them
    size_t offset;
    size_t count;
    bool loaded;
    const char *message; // for a list without rows
    aka_browse_target_t target;
} browser_t;

static browser_t browser;

aka_browse_level_t *aka_browse_top(void)
{
    return browser.depth > 0 ? &browser.levels[browser.depth - 1] : NULL;
}

int aka_browse_depth(void)
{
    return browser.depth;
}

aka_browse_target_t *aka_browse_target(void)
{
    return &browser.target;
}

void aka_browse_invalidate(void)
{
    browser.loaded = false;
}

aka_browse_level_t *aka_browse_push_level(aka_browse_level_type_t type, aka_browse_kind_t kind,
                                          const char *text)
{
    if (browser.levels == NULL || browser.depth >= AKA_BROWSE_LEVELS) {
        return NULL;
    }
    aka_browse_level_t *level = &browser.levels[browser.depth++];
    memset(level, 0, sizeof(*level));
    level->type = type;
    level->kind = kind;
    level->list.rows = 1; // the kit decides what shows
    if (text != NULL) {
        aka_browse_copy(level->text, sizeof(level->text), text);
    }
    if (type == AKA_BROWSE_PICKER) {
        level->picker = aka_browse_picker_init("");
    }
    browser.loaded = false;
    aka_browse_letter_reset();
    return level;
}

void aka_browse_pop_level(void)
{
    if (browser.depth > 1) {
        browser.depth--;
        browser.loaded = false;
        aka_browse_letter_reset();
    }
}

void aka_browse_close_menus(void)
{
    const aka_browse_level_t *top = aka_browse_top();
    while (browser.depth > 1
           && (top->type != AKA_BROWSE_LIST || top->kind == AKA_BROWSE_PICK_PLAYLIST)) {
        aka_browse_pop_level();
        top = aka_browse_top();
    }
}

aka_browse_query_t aka_browse_query_of(const aka_browse_level_t *level)
{
    return (aka_browse_query_t){
        .kind = level->kind, .text = level->text, .album_id = level->album_id};
}

const aka_library_item_t *aka_browse_selected(void)
{
    const aka_browse_level_t *level = aka_browse_top();
    if (level == NULL || level->type != AKA_BROWSE_LIST || !browser.loaded
        || level->list.count == 0) {
        return NULL;
    }
    const size_t at = (size_t)level->list.selected;
    return at >= browser.offset && at < browser.offset + browser.count
               ? &browser.rows[at - browser.offset]
               : NULL;
}

// ---- reading ----

static bool from_library(aka_browse_kind_t kind)
{
    return kind <= AKA_BROWSE_SEARCH;
}

static const char *empty_message(const aka_browse_level_t *level, esp_err_t err)
{
    if (!from_library(level->kind) && level->kind != AKA_BROWSE_QUEUE && !aka_browse_port_card()) {
        return "No card";
    }
    switch (level->kind) {
    case AKA_BROWSE_FAVOURITES: return err == ESP_OK ? "No favourites" : "Card error";
    case AKA_BROWSE_PLAYLIST: return err == ESP_OK ? "Empty" : "Card error";
    case AKA_BROWSE_PLAYLISTS:
    case AKA_BROWSE_PICK_PLAYLIST: return "Card error";
    case AKA_BROWSE_QUEUE: return "Queue empty";
    case AKA_BROWSE_SEARCH: return err == ESP_OK ? "No results" : "No music";
    default: return "No music";
    }
}

// Keeps the selection in the list, also after it has become shorter.
static aka_list_t fitted(aka_list_t list, int count)
{
    list.count = count;
    if (count == 0) {
        list.selected = 0;
        return list;
    }
    list.selected = list.selected < count ? list.selected : count - 1;
    return aka_list_scroll(list, 0);
}

static void read_page(aka_browse_level_t *level, size_t offset)
{
    const aka_browse_query_t query = aka_browse_query_of(level);
    aka_library_result_t result = {0};
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (from_library(level->kind) || level->kind == AKA_BROWSE_QUEUE || aka_browse_port_card()) {
        err = aka_browse_fetch(&query, offset, browser.rows, AKA_LIBRARY_PAGE, &result);
    }
    browser.offset = offset;
    browser.count = err == ESP_OK ? result.count : 0;
    browser.loaded = true;
    level->list = fitted(level->list, err == ESP_OK ? (int)result.total : 0);
    browser.message = level->list.count == 0 ? empty_message(level, err) : NULL;
}

// The rows that may be drawn: [first, end).
static size_t window_first(const aka_list_t *list)
{
    return list->selected > ROWS_BEFORE ? (size_t)(list->selected - ROWS_BEFORE) : 0;
}

static size_t window_end(const aka_list_t *list)
{
    const int end = list->selected + ROWS_AFTER + 1;
    return (size_t)(end < list->count ? end : list->count);
}

static bool at_hand(const aka_list_t *list)
{
    return browser.loaded && window_first(list) >= browser.offset
           && window_end(list) <= browser.offset + browser.count;
}

// A page that holds those rows and reaches far ahead: forwards on the way down,
// backwards on the way up.
static size_t page_offset(const aka_list_t *list)
{
    const bool down = !browser.loaded || window_first(list) >= browser.offset;
    const int offset = down ? list->selected - KEPT_BEHIND
                            : list->selected + KEPT_BEHIND + 1 - AKA_LIBRARY_PAGE;
    return offset > 0 ? (size_t)offset : 0;
}

static bool path_rows(aka_browse_kind_t kind)
{
    return kind == AKA_BROWSE_FAVOURITES || kind == AKA_BROWSE_PLAYLIST || kind == AKA_BROWSE_QUEUE;
}

// Others change the queue: whether the rows at hand are no longer its entries.
static bool queue_changed(const aka_list_t *list)
{
    if (!browser.loaded || aka_queue_length() != (size_t)list->count) {
        return true;
    }
    static aka_queue_entry_t entry; // UI task only; off its small stack
    for (size_t i = 0; i < browser.count; i++) {
        const aka_library_item_t *row = &browser.rows[i];
        if (aka_queue_get(browser.offset + i, &entry) != ESP_OK || entry.cue_track != row->track
            || strcmp(entry.path, row->path) != 0) {
            return true;
        }
    }
    return false;
}

void aka_browse_sync(void)
{
    aka_browse_level_t *level = aka_browse_top();
    if (level == NULL || level->type != AKA_BROWSE_LIST) {
        return;
    }
    // An empty list may only have been early: the library may still have been
    // loading.
    if (level->list.count == 0
        || (level->kind == AKA_BROWSE_QUEUE && queue_changed(&level->list))) {
        browser.loaded = false;
    }
    if (!at_hand(&level->list)) {
        read_page(level, page_offset(&level->list));
        // The list got shorter and the rows to show are before the page.
        if (level->list.count > 0 && !at_hand(&level->list)) {
            read_page(level, page_offset(&level->list));
        }
    }
    if (path_rows(level->kind) && at_hand(&level->list)) {
        const size_t first = window_first(&level->list);
        aka_browse_titles(browser.rows + (first - browser.offset),
                          window_end(&level->list) - first);
    }
}

static bool allocate(void)
{
    if (browser.levels == NULL) {
        browser.levels = aka_browse_port_alloc(AKA_BROWSE_LEVELS * sizeof(*browser.levels));
    }
    if (browser.rows == NULL) {
        browser.rows = aka_browse_port_alloc(AKA_LIBRARY_PAGE * sizeof(*browser.rows));
    }
    return browser.levels != NULL && browser.rows != NULL;
}

void aka_browse_view_open(aka_browse_level_type_t type, aka_browse_kind_t kind)
{
    if (!allocate()) {
        return; // draw() says so
    }
    browser.loaded = false;
    aka_browse_letter_reset();
    if (!browser.started || browser.root_type != type || browser.root_kind != kind) {
        browser.started = true;
        browser.root_type = type;
        browser.root_kind = kind;
        browser.depth = 0;
        aka_browse_level_t *level = aka_browse_push_level(type, kind, "");
        // The queue opens where it is.
        if (kind == AKA_BROWSE_QUEUE && aka_queue_current() >= 0) {
            level->list.selected = aka_queue_current();
        }
    }
}

// ---- what is at hand, for the drawing ----

const aka_library_item_t *aka_browse_row(int index)
{
    if (!browser.loaded || index < 0 || (size_t)index < browser.offset
        || (size_t)index >= browser.offset + browser.count) {
        return NULL;
    }
    return &browser.rows[(size_t)index - browser.offset];
}

const char *aka_browse_message(void)
{
    return browser.message;
}

bool aka_browse_loaded(void)
{
    return browser.loaded;
}
