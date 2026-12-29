// The browsing state that the screens share, and how it is drawn. One screen is
// visible at a time, so there is one state: a stack of levels (a list, a list
// inside it, a menu, the character picker). Only the UI task uses it.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "browse_data.h"
#include "browse_picker.h"

#define AKA_BROWSE_LEVELS 16

typedef enum {
    AKA_BROWSE_LIST,
    AKA_BROWSE_TRACK_MENU,    // of the track `target`
    AKA_BROWSE_PLAYLIST_MENU, // of the playlist `text`
    AKA_BROWSE_PICKER,
} aka_browse_level_type_t;

typedef enum {
    AKA_BROWSE_FOR_SEARCH,
    AKA_BROWSE_FOR_NEW,         // `text`: the default name
    AKA_BROWSE_FOR_NEW_AND_ADD, // `text`: the default name
    AKA_BROWSE_FOR_RENAME,      // `text`: the old name
} aka_browse_purpose_t;

// The rows of the track menu.
typedef enum {
    AKA_BROWSE_PLAY_NEXT,
    AKA_BROWSE_ADD_TO_QUEUE,
    AKA_BROWSE_ADD_TO_PLAYLIST,
    AKA_BROWSE_FAVOURITE,
    AKA_BROWSE_PLAY_ALBUM,
    AKA_BROWSE_REMOVE, // only for an entry of a playlist
    AKA_BROWSE_TRACK_MENU_ROWS,
} aka_browse_track_row_t;

typedef enum {
    AKA_BROWSE_RENAME,
    AKA_BROWSE_DELETE,
    AKA_BROWSE_PLAYLIST_MENU_ROWS,
} aka_browse_playlist_row_t;

typedef struct {
    aka_browse_level_type_t type;
    aka_browse_kind_t kind;
    uint32_t album_id;
    char text[AKA_LIBRARY_PATH_BYTES];
    aka_list_t list;                    // selection and scroll position
    aka_browse_purpose_t purpose;
    aka_browse_picker_t picker;
    bool announced; // the picker has said what it types
} aka_browse_level_t;

// The track a menu was opened for.
typedef struct {
    aka_library_item_t item;
    size_t index; // of its row in the list
    bool favourite;
} aka_browse_target_t;

// Makes the state that of the screen with this first level. The same screen
// again keeps where it was; its list is read again, by the first draw.
void aka_browse_view_open(aka_browse_level_type_t type, aka_browse_kind_t kind);
// The screens' draw callback (browse_draw.c).
void aka_browse_view_draw(void);

// The level on top; NULL before aka_browse_view_open() or without memory.
aka_browse_level_t *aka_browse_top(void);
int aka_browse_depth(void);
// A new level on top, with its list not yet read; NULL if there is no room.
aka_browse_level_t *aka_browse_push_level(aka_browse_level_type_t type, aka_browse_kind_t kind,
                                          const char *text);
void aka_browse_pop_level(void);
// Pops menus, the playlist choice and the picker, down to the list under them.
void aka_browse_close_menus(void);
// The list on top is out of date.
void aka_browse_invalidate(void);
// Reads what the top level shows, if it is not at hand. After every change.
void aka_browse_sync(void);

// Row `index` of the list on top, or NULL if it is not at hand.
const aka_library_item_t *aka_browse_row(int index);
// Why the list on top has no rows, or NULL.
const char *aka_browse_message(void);
// Whether the list on top has been read.
bool aka_browse_loaded(void);
// The selected row of the list on top, or NULL.
const aka_library_item_t *aka_browse_selected(void);
aka_browse_query_t aka_browse_query_of(const aka_browse_level_t *level);
aka_browse_target_t *aka_browse_target(void);

// Letter mode (browse_letter.c): a fast spin of the knob in a long alphabetical
// list jumps from letter to letter until the knob rests.

// A step of the knob in the list on top. True if letter mode took it, and the
// selection is where it wants it; false to move by rows.
bool aka_browse_letter_step(aka_browse_level_t *level, int steps);
// The letter that fills the screen now, or NULL; `left_ms`: how long it stays
// without another step.
const char *aka_browse_letter_shown(uint32_t *left_ms);
// A push of the knob, `held` a long one: ends letter mode with the chosen row
// chosen. True if the push began while the mode was on, so it does nothing more.
bool aka_browse_letter_end(bool held);
// Forgets the steps and the mode: the list on top is another one.
void aka_browse_letter_reset(void);

// The keys (browse_actions.c).
bool aka_browse_on_event(const aka_event_key_t *key);
