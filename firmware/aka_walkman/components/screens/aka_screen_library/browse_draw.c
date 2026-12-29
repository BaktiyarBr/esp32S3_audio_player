// What the browse screens show, drawn by the looks' kit: a list, a menu of a
// track or playlist, the character picker.
#include <stdio.h>

#include "aka_look.h"
#include "aka_queue.h"
#include "aka_session.h"
#include "aka_ui.h"
#include "browse_view.h"

#define LABEL_BYTES (AKA_LIBRARY_NAME_BYTES + 8) // a CUE track's number or '/'
#define VALUE_BYTES 16
#define MS_PER_S 1000u
#define CASSETTE_SIDES 3 // neighbours of the picker to each side

// The picker's characters in the order of its choices; the last three are
// blanks, over which draw_chosen() and draw_side() write what they do.
#define LETTERS "abcdefghijklmnopqrstuvwxyz0123456789   "
_Static_assert(sizeof(LETTERS) == AKA_BROWSE_PICK_COUNT + 1, "a character for every choice");

// ---- lists ----

typedef struct {
    aka_browse_kind_t kind;
    int marked; // of the queue
} shown_list_t;

// The entry of the queue that is `NOW`, or -1: the current one. With none, play
// starts at the first, so that one is marked; but not while something else
// plays, or when shuffle decides which entry is first.
static int marked_entry(void)
{
    static aka_session_info_t session; // large
    const int current = aka_queue_current();
    if (current >= 0 || aka_queue_shuffle()) {
        return current;
    }
    const bool stopped = aka_session_info(&session) != ESP_OK
                         || session.state == AKA_SESSION_STOPPED;
    return stopped ? 0 : -1;
}

static void length_text(uint32_t ms, char *out, size_t size)
{
    const unsigned s = (unsigned)(ms / MS_PER_S);
    if (ms == 0) {
        out[0] = '\0'; // unknown
    } else if (s >= 3600) {
        snprintf(out, size, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
    } else {
        snprintf(out, size, "%u:%02u", s / 60, s % 60);
    }
}

static aka_look_row_t list_row(int index, void *ctx)
{
    static char label[LABEL_BYTES];
    static char value[VALUE_BYTES];
    const shown_list_t *shown = ctx;
    const aka_library_item_t *item = aka_browse_row(index);
    if (item == NULL) {
        return (aka_look_row_t){.label = ""}; // passed over by a long turn
    }
    value[0] = '\0';
    if (shown->kind == AKA_BROWSE_QUEUE) {
        if (item->track > 0) { // a CUE track: the number first, it is what differs
            snprintf(label, sizeof(label), "%u %.100s", item->track, item->name);
        } else {
            snprintf(label, sizeof(label), "%s", item->name);
        }
        if (index == shown->marked) {
            snprintf(value, sizeof(value), "NOW");
        } else {
            snprintf(value, sizeof(value), "%d", index + 1);
        }
    } else if (shown->kind == AKA_BROWSE_FOLDER && item->kind == AKA_LIBRARY_ITEM_FOLDER) {
        snprintf(label, sizeof(label), "%s/", item->name);
    } else {
        snprintf(label, sizeof(label), "%s", item->name);
        if (item->kind == AKA_LIBRARY_ITEM_TRACK) {
            length_text(item->duration_ms, value, sizeof(value));
        }
    }
    return (aka_look_row_t){.label = label, .value = value};
}

// A list without rows: which one, and why.
static void draw_message(aka_browse_kind_t kind, const char *message)
{
    switch (kind) {
    case AKA_BROWSE_QUEUE: aka_look_notice(AKA_LOOK_ICON_QUEUE, "Queue", message); break;
    case AKA_BROWSE_SEARCH: aka_look_notice(AKA_LOOK_ICON_SEARCH, "Search", message); break;
    default: aka_look_notice(AKA_LOOK_ICON_LIBRARY, "Library", message); break;
    }
}

static void draw_list(const aka_browse_level_t *level)
{
    const aka_list_t list = level->list;
    if (list.count == 0 || !aka_browse_loaded()) {
        const char *message = aka_browse_message();
        draw_message(level->kind, message != NULL ? message : "No music");
        return;
    }
    shown_list_t shown = {.kind = level->kind,
                          .marked = level->kind == AKA_BROWSE_QUEUE ? marked_entry() : -1};
    aka_look_rows(&(aka_look_list_t){
        .count = list.count, .selected = list.selected, .row = list_row, .ctx = &shown});
}

// ---- menus ----

// The first row names what the menu is about; the knob does not reach it.
static aka_look_row_t menu_row(int index, void *ctx)
{
    const char *const *rows = ctx;
    return (aka_look_row_t){.label = rows[index]};
}

static void draw_menu(const aka_browse_level_t *level)
{
    const bool track = level->type == AKA_BROWSE_TRACK_MENU;
    const char *rows[1 + AKA_BROWSE_TRACK_MENU_ROWS] = {
        [0] = track ? aka_browse_target()->item.name : level->text,
    };
    if (track) {
        const char **entries = rows + 1;
        entries[AKA_BROWSE_PLAY_NEXT] = "Play next";
        entries[AKA_BROWSE_ADD_TO_QUEUE] = "Add to queue";
        entries[AKA_BROWSE_ADD_TO_PLAYLIST] = "Add to playlist";
        entries[AKA_BROWSE_FAVOURITE] = aka_browse_target()->favourite ? "Favourite off"
                                                                       : "Favourite on";
        entries[AKA_BROWSE_PLAY_ALBUM] = "Play album";
        entries[AKA_BROWSE_REMOVE] = "Remove";
    } else {
        rows[1 + AKA_BROWSE_RENAME] = "Rename";
        rows[1 + AKA_BROWSE_DELETE] = "Delete";
    }
    aka_look_rows(&(aka_look_list_t){.count = 1 + level->list.count,
                                     .selected = 1 + level->list.selected,
                                     .row = menu_row,
                                     .ctx = (void *)rows});
}

// ---- the character picker ----

// The space, delete and OK have no character: this goes where the kit drew the
// chosen one.
static void draw_chosen(int at)
{
    const bool loud = aka_look() == AKA_LOOK_LOUD;
    if (at == AKA_BROWSE_PICK_SPACE) {
        if (loud) {
            aka_type_rect(29, 31, 26, 4, AKA_INK_CLEAR);
        } else {
            aka_type_rect(37, 39, 10, 2, AKA_INK_CLEAR);
        }
        return;
    }
    if (at != AKA_BROWSE_PICK_DELETE && at != AKA_BROWSE_PICK_OK) {
        return;
    }
    const char *word = aka_browse_picker_label(at);
    if (loud) {
        aka_type_stretch(word, 27, 8, 30, 20, AKA_INK_CLEAR, NULL);
    } else {
        aka_type_mini(word, 42 - aka_type_mini_width(word) / 2, 31, AKA_INK_CLEAR);
    }
}

// And where the kit drew the chosen one's neighbours, a mark or a word at
// `centre` with its top at `y`.
static void draw_side(int at, int centre, int y, aka_ink_t ink)
{
    if (at == AKA_BROWSE_PICK_SPACE) {
        aka_type_rect(centre - 3, y + 3, 6, 2, ink);
    } else if (at == AKA_BROWSE_PICK_DELETE || at == AKA_BROWSE_PICK_OK) {
        const char *word = aka_browse_picker_label(at);
        aka_type_mini(word, centre - aka_type_mini_width(word) / 2, y, ink);
    }
}

// The neighbours in sight: one to each side in Loud type, three in Cassette.
static void draw_sides(aka_browse_picker_t picker)
{
    const bool loud = aka_look() == AKA_LOOK_LOUD;
    const int reach = loud ? 1 : CASSETTE_SIDES;
    for (int step = -reach; step <= reach; step++) {
        if (step == 0) {
            continue;
        }
        const int at = aka_browse_picker_turn(picker, step).at;
        if (loud) {
            draw_side(at, 42 + step * 29, 16, AKA_INK_CLEAR);
        } else {
            draw_side(at, 42 + step * 11 + (step > 0 ? 4 : -4), 31, AKA_INK_DARK);
        }
    }
}

// The picker has no title: what is typed is said once, as a message.
static void announce(aka_browse_level_t *level)
{
    static const char *const PURPOSES[] = {[AKA_BROWSE_FOR_SEARCH] = "Search",
                                           [AKA_BROWSE_FOR_NEW] = "New playlist",
                                           [AKA_BROWSE_FOR_NEW_AND_ADD] = "New playlist",
                                           [AKA_BROWSE_FOR_RENAME] = "Rename"};
    if (!level->announced) {
        level->announced = aka_ui_toast(PURPOSES[level->purpose]) == ESP_OK;
    }
}

static void draw_picker(aka_browse_level_t *level)
{
    announce(level);
    const aka_browse_picker_t *picker = &level->picker;
    const bool new_name = level->purpose == AKA_BROWSE_FOR_NEW
                          || level->purpose == AKA_BROWSE_FOR_NEW_AND_ADD;
    // With nothing typed, OK takes the name offered: it shows what OK would do.
    const bool offered = new_name && picker->text[0] == '\0' && picker->at == AKA_BROWSE_PICK_OK;
    aka_look_picker(offered ? level->text : picker->text, LETTERS, picker->at);
    draw_chosen(picker->at);
    draw_sides(*picker);
}

void aka_browse_view_draw(void)
{
    if (!aka_browse_loaded()) {
        aka_browse_sync(); // the screen has just opened
    }
    aka_browse_level_t *level = aka_browse_top();
    if (level == NULL) {
        draw_message(AKA_BROWSE_TRACKS, "No memory");
        return;
    }
    uint32_t left_ms = 0;
    const char *letter = aka_browse_letter_shown(&left_ms);
    if (letter != NULL) {
        aka_look_letter(letter);
        aka_ui_redraw_in(left_ms);
        return;
    }
    switch (level->type) {
    case AKA_BROWSE_LIST: draw_list(level); break;
    case AKA_BROWSE_TRACK_MENU:
    case AKA_BROWSE_PLAYLIST_MENU: draw_menu(level); break;
    case AKA_BROWSE_PICKER: draw_picker(level); break;
    }
}
