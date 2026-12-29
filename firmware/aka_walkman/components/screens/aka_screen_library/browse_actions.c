// What the keys do on a list, a menu and the character picker.
#include <stdio.h>
#include <string.h>

#include "aka_queue.h"
#include "browse_play.h"
#include "browse_port.h"
#include "browse_view.h"
#include "esp_log.h"

#define POPUP_NAME_BYTES 25 // of a name in a popup, which has three lines

static const char *TAG = "browse";

static bool back_held; // the current MX4 press was a long one

// What a popup confirms. It is kept apart from the levels, which may be others
// by the time the answer comes.
static struct {
    size_t index;                     // queue entry
    char text[AKA_BROWSE_PATH_BYTES]; // its path, or the playlist's name
} pending;

static void toast(const char *text)
{
    (void)aka_ui_toast(text); // a lost one is logged by the UI
}

// Says what went wrong; true if nothing did.
static bool succeeded(esp_err_t err)
{
    const char *reason = NULL;
    switch (err) {
    case ESP_OK: return true;
    case ESP_ERR_NOT_FOUND: reason = "Not found"; break;
    case ESP_ERR_INVALID_ARG: reason = "Bad name"; break;
    case ESP_ERR_INVALID_STATE: reason = "Name in use"; break;
    case ESP_ERR_INVALID_SIZE: reason = "Path too long"; break;
    case ESP_ERR_NO_MEM: reason = "No memory"; break;
    case ESP_ERR_NOT_SUPPORTED: reason = "Cannot play"; break;
    default: reason = "Failed"; break;
    }
    ESP_LOGW(TAG, "action rc=%s", esp_err_to_name(err));
    toast(aka_browse_port_card() ? reason : "No card");
    return false;
}

static aka_browse_level_t *enter_level(aka_browse_level_type_t type, aka_browse_kind_t kind,
                                       const char *text, const char *title)
{
    aka_browse_level_t *level = aka_browse_push_level(type, kind, text, title);
    if (level == NULL) {
        toast("Too deep");
    }
    return level;
}

static void open_list(aka_browse_kind_t kind, const char *text, const char *title)
{
    (void)enter_level(AKA_BROWSE_LIST, kind, text, title);
}

// ---- the character picker ----

static void open_picker(aka_browse_purpose_t purpose, const char *text)
{
    aka_browse_level_t *level = enter_level(AKA_BROWSE_PICKER, AKA_BROWSE_PLAYLISTS, text, NULL);
    if (level != NULL) {
        level->purpose = purpose;
        level->picker = aka_browse_picker_init(purpose == AKA_BROWSE_FOR_RENAME ? text : "");
    }
}

static void open_name_picker(aka_browse_purpose_t purpose)
{
    char name[AKA_BROWSE_NAME_BYTES];
    aka_browse_pl_default_name(name, sizeof(name));
    open_picker(purpose, name);
}

static void add_target(const char *playlist)
{
    if (succeeded(aka_browse_pl_add(playlist, aka_browse_target()->item.path))) {
        aka_browse_close_menus();
        toast("Added");
    }
}

static void submit_new(const aka_browse_level_t *level)
{
    char name[AKA_BROWSE_NAME_BYTES];
    const bool given = level->picker.text[0] != '\0';
    aka_browse_copy(name, sizeof(name), given ? level->picker.text : level->text);
    const bool add = level->purpose == AKA_BROWSE_FOR_NEW_AND_ADD;
    if (!succeeded(aka_browse_pl_create(name))) {
        return;
    }
    if (add) {
        add_target(name);
    } else {
        aka_browse_pop_level();
    }
}

static void submit_rename(const aka_browse_level_t *level)
{
    if (strcmp(level->text, level->picker.text) == 0
        || succeeded(aka_browse_pl_rename(level->text, level->picker.text))) {
        aka_browse_close_menus();
    }
}

static void submit(const aka_browse_level_t *level)
{
    switch (level->purpose) {
    case AKA_BROWSE_FOR_SEARCH:
        if (level->picker.text[0] == '\0') {
            toast("Type a name");
        } else {
            open_list(AKA_BROWSE_SEARCH, level->picker.text, "RESULTS");
        }
        break;
    case AKA_BROWSE_FOR_NEW:
    case AKA_BROWSE_FOR_NEW_AND_ADD: submit_new(level); break;
    case AKA_BROWSE_FOR_RENAME: submit_rename(level); break;
    }
}

// ---- the menus ----

static void queue_target(bool next)
{
    if (succeeded(aka_browse_queue_track(aka_browse_target()->item.path, next))) {
        aka_browse_close_menus();
        toast(next ? "Plays next" : "Added to queue");
    }
}

static void toggle_favourite(void)
{
    const aka_browse_target_t *target = aka_browse_target();
    const esp_err_t err = target->favourite ? aka_browse_fav_remove(target->item.path)
                                            : aka_browse_fav_add(target->item.path);
    if (succeeded(err)) {
        toast(target->favourite ? "Favourite off" : "Favourite on");
        aka_browse_close_menus();
    }
}

static void remove_entry(void)
{
    const size_t index = aka_browse_target()->index;
    aka_browse_close_menus();
    const aka_browse_level_t *list = aka_browse_top();
    (void)succeeded(aka_browse_pl_remove(list->text, index));
    aka_browse_invalidate();
}

static void play_album(void)
{
    if (succeeded(aka_browse_play_album(&aka_browse_target()->item))) {
        aka_browse_close_menus();
    }
}

static void track_menu_select(int row)
{
    switch ((aka_browse_track_row_t)row) {
    case AKA_BROWSE_PLAY_NEXT: queue_target(true); break;
    case AKA_BROWSE_ADD_TO_QUEUE: queue_target(false); break;
    case AKA_BROWSE_ADD_TO_PLAYLIST: open_list(AKA_BROWSE_PICK_PLAYLIST, "", "ADD TO"); break;
    case AKA_BROWSE_FAVOURITE: toggle_favourite(); break;
    case AKA_BROWSE_PLAY_ALBUM: play_album(); break;
    case AKA_BROWSE_REMOVE: remove_entry(); break;
    case AKA_BROWSE_TRACK_MENU_ROWS: break;
    }
}

static void delete_answered(bool selected, void *ctx)
{
    (void)ctx;
    if (selected) {
        (void)succeeded(aka_browse_pl_delete(pending.text));
        aka_browse_close_menus();
        aka_browse_invalidate();
        aka_browse_sync();
    }
}

static void confirm(const char *verb, const char *name, aka_popup_done_fn done)
{
    char shown[POPUP_NAME_BYTES];
    char text[AKA_UI_TEXT_BYTES];
    aka_browse_copy(shown, sizeof(shown), name);
    snprintf(text, sizeof(text), "%s %s?", verb, shown);
    (void)aka_ui_popup(text, done, NULL); // a lost one is logged by the UI
}

static void playlist_menu_select(const aka_browse_level_t *level, int row)
{
    if (row == AKA_BROWSE_RENAME) {
        open_picker(AKA_BROWSE_FOR_RENAME, level->text);
    } else {
        aka_browse_copy(pending.text, sizeof(pending.text), level->text);
        confirm("Delete", level->text, delete_answered);
    }
}

// ---- the lists ----

static void play(const aka_browse_level_t *level)
{
    const aka_browse_query_t query = aka_browse_query_of(level);
    (void)succeeded(aka_browse_play_list(&query, (size_t)level->list.selected));
    // A favourite or a playlist entry whose file is gone stays in its list.
}

static void select_playlist(const aka_browse_level_t *level, const aka_library_item_t *row)
{
    const bool adding = level->kind == AKA_BROWSE_PICK_PLAYLIST;
    if (row->id == AKA_BROWSE_NEW_PLAYLIST) {
        open_name_picker(adding ? AKA_BROWSE_FOR_NEW_AND_ADD : AKA_BROWSE_FOR_NEW);
    } else if (adding) {
        add_target(row->name);
    } else {
        open_list(AKA_BROWSE_PLAYLIST, row->name, row->name);
    }
}

static void list_select(const aka_browse_level_t *level)
{
    const aka_library_item_t *row = aka_browse_selected();
    if (row == NULL) {
        return;
    }
    switch (level->kind) {
    case AKA_BROWSE_ARTISTS: open_list(AKA_BROWSE_ARTIST_ALBUMS, row->name, row->name); break;
    case AKA_BROWSE_ALBUMS:
    case AKA_BROWSE_ARTIST_ALBUMS: {
        const uint32_t id = row->id;
        aka_browse_level_t *tracks = enter_level(AKA_BROWSE_LIST, AKA_BROWSE_ALBUM_TRACKS, "",
                                                 row->name);
        if (tracks != NULL) {
            tracks->album_id = id;
        }
        break;
    }
    // aka_library cannot list the tracks of a genre.
    case AKA_BROWSE_GENRES: toast("Genres cannot be opened yet"); break;
    case AKA_BROWSE_FOLDER:
        if (row->kind == AKA_LIBRARY_ITEM_FOLDER) {
            open_list(AKA_BROWSE_FOLDER, row->path, row->name);
        } else {
            play(level);
        }
        break;
    case AKA_BROWSE_PLAYLISTS:
    case AKA_BROWSE_PICK_PLAYLIST: select_playlist(level, row); break;
    case AKA_BROWSE_QUEUE: break;
    default: play(level); break;
    }
}

static void remove_answered(bool selected, void *ctx)
{
    (void)ctx;
    if (!selected) {
        return;
    }
    static aka_queue_entry_t entry; // UI task only; off its small stack
    if (aka_queue_get(pending.index, &entry) == ESP_OK && strcmp(entry.path, pending.text) == 0) {
        (void)succeeded(aka_queue_remove(pending.index));
    } else {
        toast("Queue changed");
    }
    aka_browse_invalidate();
    aka_browse_sync();
}

static void open_track_menu(const aka_browse_level_t *level, const aka_library_item_t *row)
{
    aka_browse_target_t *target = aka_browse_target();
    target->item = *row;
    target->index = (size_t)level->list.selected;
    // The library names an untagged track's album "Unknown", so a row without
    // one is only a path: ask again.
    if (target->item.album[0] == '\0') {
        target->item.id = AKA_BROWSE_UNTITLED;
        aka_browse_titles(&target->item, 1);
    }
    target->favourite = aka_browse_fav_has(target->item.path);
    const bool removable = level->kind == AKA_BROWSE_PLAYLIST;
    aka_browse_level_t *menu = enter_level(AKA_BROWSE_TRACK_MENU, level->kind, "",
                                           target->item.name);
    if (menu != NULL) {
        menu->list.count = removable ? AKA_BROWSE_TRACK_MENU_ROWS : AKA_BROWSE_REMOVE;
    }
}

// The long press: a menu, or for the queue the question whether to delete.
static void list_hold(const aka_browse_level_t *level)
{
    const aka_library_item_t *row = aka_browse_selected();
    if (row == NULL) {
        return;
    }
    if (level->kind == AKA_BROWSE_QUEUE) {
        pending.index = (size_t)level->list.selected;
        aka_browse_copy(pending.text, sizeof(pending.text), row->path);
        confirm("Remove", row->name, remove_answered);
    } else if (level->kind == AKA_BROWSE_PLAYLISTS && row->id != AKA_BROWSE_NEW_PLAYLIST) {
        aka_browse_level_t *menu = enter_level(AKA_BROWSE_PLAYLIST_MENU, AKA_BROWSE_PLAYLISTS,
                                               row->name, row->name);
        if (menu != NULL) {
            menu->list.count = AKA_BROWSE_PLAYLIST_MENU_ROWS;
        }
    } else if (row->kind == AKA_LIBRARY_ITEM_TRACK) {
        open_track_menu(level, row);
    }
}

// ---- keys ----

static void turn(aka_browse_level_t *level, int steps)
{
    if (level->type == AKA_BROWSE_PICKER) {
        level->picker = aka_browse_picker_turn(level->picker, steps);
    } else {
        level->list = aka_list_scroll(level->list, steps);
    }
}

// Not inlined: its copies of the picker would be on the stack under every
// selection, and the UI task's stack is small.
static __attribute__((noinline)) void push_picker(aka_browse_level_t *level)
{
    bool submitted = false;
    level->picker = aka_browse_picker_push(level->picker, &submitted);
    if (submitted) {
        submit(level);
    }
}

static void push_knob(aka_browse_level_t *level)
{
    switch (level->type) {
    case AKA_BROWSE_LIST: list_select(level); break;
    case AKA_BROWSE_TRACK_MENU: track_menu_select(aka_list_selected(level->list)); break;
    case AKA_BROWSE_PLAYLIST_MENU:
        playlist_menu_select(level, aka_list_selected(level->list));
        break;
    case AKA_BROWSE_PICKER: push_picker(level); break;
    }
}

// MX4 goes back one level; on the first one the UI leaves the screen.
static bool go_back(const aka_event_key_t *key)
{
    if (key->action == AKA_KEY_PRESS) {
        back_held = false;
    } else if (key->action == AKA_KEY_LONG) {
        back_held = true;
    } else if (key->action == AKA_KEY_RELEASE) {
        const bool held = back_held;
        back_held = false;
        if (!held && aka_browse_depth() > 1) {
            aka_browse_pop_level();
            aka_browse_sync();
            return true;
        }
    }
    return false;
}

bool aka_browse_on_event(const aka_event_key_t *key)
{
    aka_browse_level_t *level = aka_browse_top();
    if (level == NULL) {
        return false;
    }
    if (key->key == AKA_KEY_MX4) {
        return go_back(key);
    }
    const int steps = aka_list_steps(key);
    const bool knob = key->key == AKA_KEY_ENC
                      && (key->action == AKA_KEY_PUSH || key->action == AKA_KEY_LONG);
    if (steps != 0) {
        aka_browse_sync(); // the knob moves in the list as it is now
        turn(level, steps);
    } else if (knob && key->action == AKA_KEY_PUSH) {
        push_knob(level);
    } else if (knob && level->type == AKA_BROWSE_LIST) {
        list_hold(level);
    } else {
        return false;
    }
    aka_browse_sync();
    return true;
}
