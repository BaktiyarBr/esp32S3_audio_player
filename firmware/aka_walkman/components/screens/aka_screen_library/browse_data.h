// Where the rows of a list come from: the library, the favourites, the
// playlists or the queue. Rows are library items, fetched a page at a time.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_library.h"
#include "browse_store.h"
#include "esp_err.h"

typedef enum {
    AKA_BROWSE_ARTISTS,
    AKA_BROWSE_ALBUMS,
    AKA_BROWSE_ARTIST_ALBUMS, // of the artist `text`
    AKA_BROWSE_ALBUM_TRACKS,  // of the album `album_id`
    AKA_BROWSE_TRACKS,        // every track
    AKA_BROWSE_GENRES,
    AKA_BROWSE_FOLDER, // the folder `text`, "" for the card
    AKA_BROWSE_SEARCH, // the tracks that match `text`
    AKA_BROWSE_FAVOURITES,
    AKA_BROWSE_PLAYLISTS,     // "New playlist", then the playlists
    AKA_BROWSE_PICK_PLAYLIST, // the same, to add a track to one
    AKA_BROWSE_PLAYLIST,      // the entries of the playlist `text`
    AKA_BROWSE_QUEUE,
} aka_browse_kind_t;

typedef struct {
    aka_browse_kind_t kind;
    const char *text;
    uint32_t album_id;
} aka_browse_query_t;

// `id` of a track row that is only a path so far: its name is the file name.
#define AKA_BROWSE_UNTITLED UINT32_MAX
// `id` of the "New playlist" row.
#define AKA_BROWSE_NEW_PLAYLIST 1

// Up to `max` rows from `offset`. Errors of aka_library_query(), and of the
// files for the lists that come from them.
esp_err_t aka_browse_fetch(const aka_browse_query_t *query, size_t offset,
                           aka_library_item_t *items, size_t max, aka_library_result_t *result);

// aka_library_letter() on the list `query`. ESP_ERR_NOT_SUPPORTED: a list that
// is not the library's or has no letters.
esp_err_t aka_browse_letter_of(const aka_browse_query_t *query, size_t at, int step,
                               aka_library_letter_t *out);

// Gives the untitled rows among `items` the title, artist and album that the
// library has for their path. One it does not know keeps its file name.
void aka_browse_titles(aka_library_item_t *items, size_t count);
