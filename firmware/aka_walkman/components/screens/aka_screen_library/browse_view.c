// The level stack, the page of rows at hand and the drawing. Lists are read
// when a key asks. A screen that opens reads in its first draw, which runs far
// higher up the UI task's small stack than on_enter does.
#include <stdio.h>
#include <string.h>

#include "aka_queue.h"
#include "aka_session.h"
#include "browse_port.h"
#include "browse_view.h"

#define ROWS 5       // of 6x8 below the header
#define SMALL_ROWS 6 // of 4x6, for the menus
#define LABEL_BYTES (AKA_LIBRARY_NAME_BYTES + 2)
#define COLUMNS (AKA_LCD_WIDTH / 6)
#define MESSAGE_Y 20
#define PICKER_TEXT_Y 11
#define PICKER_DEFAULT_Y 22
#define PICKER_RING_Y 33
#define PICKER_GAP 6 // between two choices of the ring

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
    // What aka_list_draw() reads: a pointer for every row of the list, of which
    // only the visible ones are set.
    const char **pointers;
    int pointer_count;
    aka_browse_target_t target;
} browser_t;

static browser_t browser;
static char labels[ROWS][LABEL_BYTES];

static const char *const ROOT_TITLES[] = {
    [AKA_BROWSE_ARTISTS] = "ARTISTS",     [AKA_BROWSE_ALBUMS] = "ALBUMS",
    [AKA_BROWSE_TRACKS] = "TRACKS",       [AKA_BROWSE_GENRES] = "GENRES",
    [AKA_BROWSE_FOLDER] = "FOLDERS",      [AKA_BROWSE_SEARCH] = "SEARCH",
    [AKA_BROWSE_FAVOURITES] = "FAVOURITES", [AKA_BROWSE_PLAYLISTS] = "PLAYLISTS",
    [AKA_BROWSE_QUEUE] = "QUEUE",
};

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

static int rows_of(aka_browse_level_type_t type)
{
    return type == AKA_BROWSE_LIST ? ROWS : SMALL_ROWS;
}

aka_browse_level_t *aka_browse_push_level(aka_browse_level_type_t type, aka_browse_kind_t kind,
                                          const char *text, const char *title)
{
    if (browser.levels == NULL || browser.depth >= AKA_BROWSE_LEVELS) {
        return NULL;
    }
    aka_browse_level_t *level = &browser.levels[browser.depth++];
    memset(level, 0, sizeof(*level));
    level->type = type;
    level->kind = kind;
    level->list.rows = rows_of(type);
    level->list.font = type == AKA_BROWSE_LIST ? AKA_LCD_FONT_6X8 : AKA_LCD_FONT_4X6;
    if (text != NULL) {
        aka_browse_copy(level->text, sizeof(level->text), text);
    }
    if (title != NULL) {
        aka_browse_copy(level->title, sizeof(level->title), title);
    }
    if (type == AKA_BROWSE_PICKER) {
        level->picker = aka_browse_picker_init("");
    }
    browser.loaded = false;
    return level;
}

void aka_browse_pop_level(void)
{
    if (browser.depth > 1) {
        browser.depth--;
        browser.loaded = false;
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
    if (!from_library(level->kind) && level->kind != AKA_BROWSE_QUEUE
        && !aka_browse_port_card()) {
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

// The list widget's own rules keep the selection visible, also after the list
// has become shorter.
static aka_list_t fitted(aka_list_t list, int count)
{
    list.count = count;
    if (count == 0) {
        list.selected = 0;
        list.first = 0;
        return list;
    }
    list.selected = list.selected < count ? list.selected : count - 1;
    const int last_first = count > list.rows ? count - list.rows : 0;
    list.first = list.first < last_first ? list.first : last_first;
    return aka_list_scroll(list, 0);
}

static bool grow_pointers(int count)
{
    if (count <= browser.pointer_count) {
        return true;
    }
    const char **pointers = aka_browse_port_alloc((size_t)count * sizeof(*pointers));
    if (pointers == NULL) {
        return false;
    }
    aka_browse_port_free(browser.pointers);
    browser.pointers = pointers;
    browser.pointer_count = count;
    return true;
}

static void read_page(aka_browse_level_t *level, size_t offset)
{
    const aka_browse_query_t query = aka_browse_query_of(level);
    aka_library_result_t result = {0};
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (from_library(level->kind) || level->kind == AKA_BROWSE_QUEUE || aka_browse_port_card()) {
        err = aka_browse_fetch(&query, offset, browser.rows, AKA_LIBRARY_PAGE, &result);
    }
    if (err == ESP_OK && !grow_pointers((int)result.total)) {
        err = ESP_ERR_NO_MEM;
    }
    browser.offset = offset;
    browser.count = err == ESP_OK ? result.count : 0;
    browser.loaded = true;
    level->list = fitted(level->list, err == ESP_OK ? (int)result.total : 0);
    browser.message = level->list.count == 0 ? empty_message(level, err) : NULL;
}

static size_t visible_count(const aka_list_t *list)
{
    const int left = list->count - list->first;
    return (size_t)(left < list->rows ? left : list->rows);
}

static bool at_hand(const aka_list_t *list)
{
    const size_t first = (size_t)list->first;
    return browser.loaded && first >= browser.offset
           && first + visible_count(list) <= browser.offset + browser.count;
}

// A page that holds the visible rows: it starts with them on the way down and
// ends with them on the way up.
static size_t page_offset(const aka_list_t *list)
{
    const size_t first = (size_t)list->first;
    if (!browser.loaded || first >= browser.offset) {
        return first;
    }
    const size_t end = first + (size_t)list->rows;
    return end > AKA_LIBRARY_PAGE ? end - AKA_LIBRARY_PAGE : 0;
}

static bool path_rows(aka_browse_kind_t kind)
{
    return kind == AKA_BROWSE_FAVOURITES || kind == AKA_BROWSE_PLAYLIST
           || kind == AKA_BROWSE_QUEUE;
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
        if (aka_queue_get(browser.offset + i, &entry) != ESP_OK
            || entry.cue_track != row->track || strcmp(entry.path, row->path) != 0) {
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
            read_page(level, (size_t)level->list.first);
        }
    }
    if (path_rows(level->kind) && at_hand(&level->list)) {
        aka_browse_titles(browser.rows + ((size_t)level->list.first - browser.offset),
                          visible_count(&level->list));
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
    if (!browser.started || browser.root_type != type || browser.root_kind != kind) {
        browser.started = true;
        browser.root_type = type;
        browser.root_kind = kind;
        browser.depth = 0;
        aka_browse_level_t *level =
            aka_browse_push_level(type, kind, "", ROOT_TITLES[kind]);
        // The queue opens where it is.
        if (kind == AKA_BROWSE_QUEUE && aka_queue_current() >= 0) {
            level->list.selected = aka_queue_current();
            level->list.first = level->list.selected;
        }
    }
}

// ---- drawing ----

static void draw_message(const char *message)
{
    const int width = (int)strlen(message) * 6;
    aka_lcd_text((AKA_LCD_WIDTH - width) / 2, MESSAGE_Y, AKA_LCD_FONT_6X8, message);
}

// The entry that `>` marks, or -1: the current one. With none, play starts at
// the first, so that one is marked; but not while something else plays, or when
// shuffle decides which entry is first.
static int marked_entry(void)
{
    static aka_session_info_t session; // large
    const int current = aka_queue_current();
    if (current >= 0 || aka_queue_shuffle()) {
        return current;
    }
    const bool stopped =
        aka_session_info(&session) != ESP_OK || session.state == AKA_SESSION_STOPPED;
    return stopped ? 0 : -1;
}

static void label_row(const aka_browse_level_t *level, int index, char *out)
{
    const aka_library_item_t *item = &browser.rows[(size_t)index - browser.offset];
    if (level->kind == AKA_BROWSE_QUEUE) {
        const char mark = index == marked_entry() ? '>' : ' ';
        if (item->track > 0) { // a CUE track: the number first, it is what differs
            snprintf(out, LABEL_BYTES, "%c%u %.100s", mark, item->track, item->name);
        } else {
            snprintf(out, LABEL_BYTES, "%c%s", mark, item->name);
        }
    } else if (level->kind == AKA_BROWSE_FOLDER && item->kind == AKA_LIBRARY_ITEM_FOLDER) {
        snprintf(out, LABEL_BYTES, "%s/", item->name);
    } else {
        snprintf(out, LABEL_BYTES, "%s", item->name);
    }
}

static void draw_list(const aka_browse_level_t *level)
{
    char counter[24];
    const aka_list_t list = level->list;
    snprintf(counter, sizeof(counter), "%d/%d", list.count > 0 ? list.selected + 1 : 0,
             list.count);
    aka_ui_header(0, level->title, counter);
    if (list.count == 0 || !at_hand(&list)) {
        draw_message(browser.message != NULL ? browser.message : "No music");
        return;
    }
    for (size_t row = 0; row < visible_count(&list); row++) {
        const int index = list.first + (int)row;
        label_row(level, index, labels[row]);
        browser.pointers[index] = labels[row];
    }
    aka_list_t shown = list;
    shown.items = browser.pointers;
    aka_list_draw(shown, AKA_UI_ROW_PIXELS);
}

static void draw_menu(const aka_browse_level_t *level)
{
    const char *rows[AKA_BROWSE_TRACK_MENU_ROWS] = {
        [AKA_BROWSE_PLAY_NEXT] = "Play next",
        [AKA_BROWSE_ADD_TO_QUEUE] = "Add to queue",
        [AKA_BROWSE_ADD_TO_PLAYLIST] = "Add to playlist",
        [AKA_BROWSE_FAVOURITE] =
            browser.target.favourite ? "Favourite off" : "Favourite on",
        [AKA_BROWSE_PLAY_ALBUM] = "Play album",
        [AKA_BROWSE_REMOVE] = "Remove",
    };
    static const char *const playlist_rows[AKA_BROWSE_PLAYLIST_MENU_ROWS] = {
        [AKA_BROWSE_RENAME] = "Rename",
        [AKA_BROWSE_DELETE] = "Delete",
    };
    aka_list_t shown = level->list;
    shown.items = level->type == AKA_BROWSE_TRACK_MENU ? rows : playlist_rows;
    aka_ui_header(0, level->title, NULL);
    aka_list_draw(shown, AKA_UI_ROW_PIXELS);
}

// The end of the text that fits in front of the cursor.
static const char *tail(const char *text)
{
    int characters = 0;
    for (const char *c = text; *c != '\0'; c++) {
        characters += ((unsigned char)*c & 0xc0) != 0x80;
    }
    while (characters > COLUMNS - 1) {
        do {
            text++;
        } while (((unsigned char)*text & 0xc0) == 0x80);
        characters--;
    }
    return text;
}

// The chosen one in the middle, inverted, its neighbours to both sides.
static void draw_ring(aka_browse_picker_t picker)
{
    const char *label = aka_browse_picker_label(picker.at);
    const int width = (int)strlen(label) * 6;
    const int x = (AKA_LCD_WIDTH - width) / 2;
    aka_lcd_text(x, PICKER_RING_Y, AKA_LCD_FONT_6X8, label);
    aka_lcd_invert_rect(x - 1, PICKER_RING_Y, width + 2, AKA_UI_ROW_PIXELS);

    int right = x + width + PICKER_GAP;
    int left = x - PICKER_GAP;
    for (int step = 1; right < AKA_LCD_WIDTH || left > 0; step++) {
        const char *next = aka_browse_picker_label(aka_browse_picker_turn(picker, step).at);
        const char *last = aka_browse_picker_label(aka_browse_picker_turn(picker, -step).at);
        if (right + (int)strlen(next) * 6 <= AKA_LCD_WIDTH) {
            aka_lcd_text(right, PICKER_RING_Y, AKA_LCD_FONT_6X8, next);
        }
        right += (int)strlen(next) * 6 + PICKER_GAP;
        left -= (int)strlen(last) * 6;
        if (left >= 0) {
            aka_lcd_text(left, PICKER_RING_Y, AKA_LCD_FONT_6X8, last);
        }
        left -= PICKER_GAP;
    }
}

static void draw_picker(const aka_browse_level_t *level)
{
    static const char *const titles[] = {[AKA_BROWSE_FOR_SEARCH] = "SEARCH",
                                         [AKA_BROWSE_FOR_NEW] = "NEW PLAYLIST",
                                         [AKA_BROWSE_FOR_NEW_AND_ADD] = "NEW PLAYLIST",
                                         [AKA_BROWSE_FOR_RENAME] = "RENAME"};
    aka_ui_header(0, titles[level->purpose], NULL);
    char line[AKA_BROWSE_NAME_BYTES + 1];
    snprintf(line, sizeof(line), "%s_", tail(level->picker.text));
    aka_lcd_text(0, PICKER_TEXT_Y, AKA_LCD_FONT_6X8, line);
    const bool new_name = level->purpose == AKA_BROWSE_FOR_NEW
                          || level->purpose == AKA_BROWSE_FOR_NEW_AND_ADD;
    if (new_name && level->picker.text[0] == '\0') {
        snprintf(line, sizeof(line), "OK: %.60s", level->text);
        aka_lcd_text(0, PICKER_DEFAULT_Y, AKA_LCD_FONT_4X6, line);
    }
    draw_ring(level->picker);
}

void aka_browse_view_draw(void)
{
    if (!browser.loaded) {
        aka_browse_sync(); // the screen has just opened
    }
    const aka_browse_level_t *level = aka_browse_top();
    if (level == NULL) {
        draw_message("No memory");
        return;
    }
    switch (level->type) {
    case AKA_BROWSE_LIST: draw_list(level); break;
    case AKA_BROWSE_TRACK_MENU:
    case AKA_BROWSE_PLAYLIST_MENU: draw_menu(level); break;
    case AKA_BROWSE_PICKER: draw_picker(level); break;
    }
}
