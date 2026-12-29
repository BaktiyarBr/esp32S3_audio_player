// One fetch for every kind of list.
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "aka_queue.h"
#include "browse_data.h"
#include "browse_port.h"

#define NEW_PLAYLIST_LABEL "+New playlist"

// The file name without its extension, as the library names an untagged track.
static void file_stem(const char *path, char *out, size_t size)
{
    const char *slash = strrchr(path, '/');
    aka_browse_copy(out, size, slash == NULL ? path : slash + 1);
    char *dot = strrchr(out, '.');
    if (dot != NULL && dot != out) {
        *dot = '\0';
    }
}

static void path_row(aka_library_item_t *item, const char *path)
{
    memset(item, 0, sizeof(*item));
    item->kind = AKA_LIBRARY_ITEM_TRACK;
    item->id = AKA_BROWSE_UNTITLED;
    aka_browse_copy(item->path, sizeof(item->path), path);
    file_stem(path, item->name, sizeof(item->name));
}

// One page of lines being collected.
typedef struct {
    aka_library_item_t *items;
    size_t max;
    size_t offset;
    aka_library_result_t *result;
} page_t;

static void take_line(void *ctx, const char *path)
{
    page_t *page = ctx;
    const size_t at = page->result->total++;
    if (at >= page->offset && page->result->count < page->max) {
        path_row(&page->items[page->result->count++], path);
    }
}

static esp_err_t fetch_queue(page_t *page)
{
    page->result->total = aka_queue_length();
    static aka_queue_entry_t entry; // UI task only; off its small stack
    while (page->result->count < page->max
           && aka_queue_get(page->offset + page->result->count, &entry) == ESP_OK) {
        aka_library_item_t *item = &page->items[page->result->count++];
        path_row(item, entry.path);
        item->track = entry.cue_track;
    }
    return ESP_OK;
}

static void playlist_row(aka_library_item_t *item, const char *name)
{
    memset(item, 0, sizeof(*item));
    item->kind = AKA_LIBRARY_ITEM_FOLDER;
    aka_browse_copy(item->name, sizeof(item->name), name);
}

// Row 0 is "New playlist", row n the playlist n - 1.
static esp_err_t fetch_playlists(page_t *page)
{
    aka_browse_names_t names;
    const esp_err_t err = aka_browse_pl_list(&names);
    if (err != ESP_OK) {
        return err;
    }
    page->result->total = names.count + 1;
    for (size_t at = page->offset; at <= names.count && page->result->count < page->max; at++) {
        aka_library_item_t *item = &page->items[page->result->count++];
        playlist_row(item, at == 0 ? NEW_PLAYLIST_LABEL : names.names[at - 1]);
        item->id = at == 0 ? AKA_BROWSE_NEW_PLAYLIST : 0;
    }
    aka_browse_names_free(&names);
    return ESP_OK;
}

// What aka_library is asked for a list that comes from it. False for the others.
static bool library_query(const aka_browse_query_t *query, aka_library_query_t *ask)
{
    *ask = (aka_library_query_t){.text = query->text, .album_id = query->album_id};
    switch (query->kind) {
    case AKA_BROWSE_ARTISTS: ask->kind = AKA_LIBRARY_ARTISTS; break;
    case AKA_BROWSE_ALBUMS:
        ask->kind = AKA_LIBRARY_ALBUMS;
        ask->text = NULL;
        break;
    case AKA_BROWSE_ARTIST_ALBUMS: ask->kind = AKA_LIBRARY_ALBUMS; break;
    case AKA_BROWSE_ALBUM_TRACKS: ask->kind = AKA_LIBRARY_TRACKS; break;
    case AKA_BROWSE_GENRES: ask->kind = AKA_LIBRARY_GENRES; break;
    case AKA_BROWSE_FOLDER: ask->kind = AKA_LIBRARY_FOLDER; break;
    case AKA_BROWSE_SEARCH: ask->kind = AKA_LIBRARY_SEARCH; break;
    case AKA_BROWSE_TRACKS: // every title holds the empty text
        ask->kind = AKA_LIBRARY_SEARCH;
        ask->text = "";
        break;
    default: return false;
    }
    return true;
}

static esp_err_t fetch_library(const aka_browse_query_t *query, size_t offset,
                               aka_library_item_t *items, size_t max, aka_library_result_t *result)
{
    aka_library_query_t ask;
    if (!library_query(query, &ask)) {
        return ESP_ERR_INVALID_ARG;
    }
    ask.offset = (uint32_t)offset;
    return aka_library_query(&ask, items, max, result);
}

esp_err_t aka_browse_letter_of(const aka_browse_query_t *query, size_t at, int step,
                               aka_library_letter_t *out)
{
    aka_library_query_t ask;
    return library_query(query, &ask) ? aka_library_letter(&ask, at, step, out)
                                      : ESP_ERR_NOT_SUPPORTED;
}

esp_err_t aka_browse_fetch(const aka_browse_query_t *query, size_t offset,
                           aka_library_item_t *items, size_t max, aka_library_result_t *result)
{
    *result = (aka_library_result_t){0};
    page_t page = {.items = items, .max = max, .offset = offset, .result = result};
    switch (query->kind) {
    case AKA_BROWSE_FAVOURITES: return aka_browse_fav_each(take_line, &page);
    case AKA_BROWSE_PLAYLIST: return aka_browse_pl_each(query->text, take_line, &page);
    case AKA_BROWSE_QUEUE: return fetch_queue(&page);
    case AKA_BROWSE_PLAYLISTS:
    case AKA_BROWSE_PICK_PLAYLIST: return fetch_playlists(&page);
    default: return fetch_library(query, offset, items, max, result);
    }
}

// ---- titles ----

static bool in_folder(const char *path, const char *folder, size_t length)
{
    return strncasecmp(path, folder, length) == 0 && path[length] == '/'
           && strchr(path + length + 1, '/') == NULL;
}

// Copies what a page of a folder says about the rows that are waiting.
static void take_titles(aka_library_item_t *items, size_t count, const aka_library_item_t *found,
                        size_t found_count)
{
    for (size_t f = 0; f < found_count; f++) {
        for (size_t i = 0; i < count; i++) {
            if (items[i].id == AKA_BROWSE_UNTITLED && found[f].kind == AKA_LIBRARY_ITEM_TRACK
                && strcasecmp(found[f].path, items[i].path) == 0) {
                items[i].id = found[f].id;
                items[i].duration_ms = found[f].duration_ms;
                memcpy(items[i].name, found[f].name, sizeof(items[i].name));
                memcpy(items[i].artist, found[f].artist, sizeof(items[i].artist));
                memcpy(items[i].album, found[f].album, sizeof(items[i].album));
            }
        }
    }
}

// Reads the library's list of one folder and names the rows that are in it.
static void title_folder(aka_library_item_t *items, size_t count, const char *folder,
                         aka_library_item_t *scratch)
{
    const aka_library_query_t base = {.kind = AKA_LIBRARY_FOLDER, .text = folder};
    aka_library_result_t result = {0};
    size_t offset = 0;
    do {
        aka_library_query_t query = base;
        query.offset = (uint32_t)offset;
        if (aka_library_query(&query, scratch, AKA_LIBRARY_PAGE, &result) != ESP_OK) {
            return;
        }
        take_titles(items, count, scratch, result.count);
        offset += result.count;
    } while (result.count > 0 && offset < result.total);
}

void aka_browse_titles(aka_library_item_t *items, size_t count)
{
    aka_library_item_t *scratch = aka_browse_port_alloc(AKA_LIBRARY_PAGE * sizeof(*scratch));
    char *folder = aka_browse_port_alloc(AKA_LIBRARY_PATH_BYTES);
    if (scratch != NULL && folder != NULL) {
        for (size_t i = 0; i < count; i++) {
            const char *slash = strrchr(items[i].path, '/');
            if (items[i].id != AKA_BROWSE_UNTITLED || slash == NULL) {
                continue;
            }
            const size_t length = (size_t)(slash - items[i].path);
            snprintf(folder, AKA_LIBRARY_PATH_BYTES, "%.*s", (int)length, items[i].path);
            // Each folder is read once: a row before this one had it, or none.
            bool done = false;
            for (size_t j = 0; j < i && !done; j++) {
                done = items[j].id == AKA_BROWSE_UNTITLED
                       && in_folder(items[j].path, folder, length);
            }
            if (!done) {
                title_folder(items, count, folder, scratch);
            }
        }
        // Not asked again at every key: a row the library does not know keeps
        // its file name until its page is read again.
        for (size_t i = 0; i < count; i++) {
            items[i].id = items[i].id == AKA_BROWSE_UNTITLED ? 0 : items[i].id;
        }
    }
    aka_browse_port_free(folder);
    aka_browse_port_free(scratch);
}
