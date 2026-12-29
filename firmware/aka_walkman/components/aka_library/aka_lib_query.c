// Browse and search queries on a loaded index.
#include <stdio.h>
#include <string.h>

#include "aka_lib_priv.h"

// One page of matches being collected.
typedef struct {
    const aka_lib_index_t *index;
    const char *root;
    aka_library_item_t *items;
    size_t max_items;
    size_t offset;
    size_t count; // written
    size_t total; // seen
} page_t;

static const char *pool_at(const page_t *page, uint32_t offset)
{
    return page->index->pool + offset;
}

// Counts a match and returns its item, zeroed, if it is on the page.
static aka_library_item_t *next_item(page_t *page, aka_library_item_kind_t kind, uint32_t id)
{
    const size_t at = page->total++;
    if (at < page->offset || page->count >= page->max_items) {
        return NULL;
    }
    aka_library_item_t *item = &page->items[page->count++];
    memset(item, 0, sizeof(*item));
    item->kind = kind;
    item->id = id;
    return item;
}

static void add_track(page_t *page, uint32_t id)
{
    aka_library_item_t *item = next_item(page, AKA_LIBRARY_ITEM_TRACK, id);
    if (item == NULL) {
        return;
    }
    const aka_lib_track_t *t = &page->index->tracks[id];
    item->tracks = 1;
    item->disc = t->disc;
    item->track = t->track;
    item->year = t->year;
    item->duration_ms = t->duration_ms;
    aka_lib_copy_text(item->name, sizeof(item->name), pool_at(page, t->title));
    aka_lib_copy_text(item->artist, sizeof(item->artist),
                      pool_at(page, page->index->artists[t->artist].name));
    aka_lib_copy_text(item->album, sizeof(item->album),
                      pool_at(page, page->index->albums[t->album].name));
    const char *folder = pool_at(page, page->index->folders[t->folder].path);
    snprintf(item->path, sizeof(item->path), "%s%s%s/%s", page->root, folder[0] != '\0' ? "/" : "",
             folder, pool_at(page, t->file));
}

static void add_artist(page_t *page, uint32_t id)
{
    aka_library_item_t *item = next_item(page, AKA_LIBRARY_ITEM_ARTIST, id);
    if (item != NULL) {
        item->tracks = page->index->artists[id].count;
        aka_lib_copy_text(item->name, sizeof(item->name),
                          pool_at(page, page->index->artists[id].name));
    }
}

static void add_genre(page_t *page, uint32_t id)
{
    aka_library_item_t *item = next_item(page, AKA_LIBRARY_ITEM_GENRE, id);
    if (item != NULL) {
        item->tracks = page->index->genres[id].count;
        aka_lib_copy_text(item->name, sizeof(item->name),
                          pool_at(page, page->index->genres[id].name));
    }
}

static void add_album(page_t *page, uint32_t id)
{
    aka_library_item_t *item = next_item(page, AKA_LIBRARY_ITEM_ALBUM, id);
    if (item != NULL) {
        const aka_lib_album_t *album = &page->index->albums[id];
        item->tracks = album->count;
        aka_lib_copy_text(item->name, sizeof(item->name), pool_at(page, album->name));
        aka_lib_copy_text(item->artist, sizeof(item->artist), pool_at(page, album->artist));
    }
}

// The matches are `count` rows of a table: only those on the page are visited.
static void add_all(page_t *page, uint32_t first, uint32_t count,
                    void (*add)(page_t *page, uint32_t id))
{
    page->total = page->offset < count ? page->offset : count;
    for (uint32_t i = (uint32_t)page->total; i < count && page->count < page->max_items; i++) {
        add(page, first + i);
    }
    page->total = count;
}

// ---- albums of an artist ----

// One byte per artist or album: whether it matched.
static uint8_t *flags(uint32_t count)
{
    uint8_t *out = aka_lib_alloc(count);
    if (out != NULL) {
        memset(out, 0, count);
    }
    return out;
}

static void mark_albums(const aka_lib_index_t *index, const char *needle, const uint8_t *artists,
                        uint8_t *albums)
{
    for (uint32_t i = 0; i < index->header->track_count; i++) {
        if (artists[index->tracks[i].artist]) {
            albums[index->tracks[i].album] = 1;
        }
    }
    for (uint32_t i = 0; i < index->header->album_count; i++) {
        char name[AKA_LIBRARY_NAME_BYTES];
        char folded[AKA_LIBRARY_NAME_BYTES];
        aka_lib_copy_text(name, sizeof(name), index->pool + index->albums[i].artist);
        aka_lib_fold(folded, name);
        if (strcmp(folded, needle) == 0) {
            albums[i] = 1;
        }
    }
}

uint8_t *aka_lib_albums_by(const aka_lib_index_t *index, const char *needle)
{
    uint8_t *artists = flags(index->header->artist_count);
    uint8_t *albums = flags(index->header->album_count);
    if (artists == NULL || albums == NULL) {
        aka_lib_free(albums);
        albums = NULL;
    } else {
        for (uint32_t i = 0; i < index->header->artist_count; i++) {
            artists[i] = strcmp(index->folded + index->artist_folded[i], needle) == 0;
        }
        mark_albums(index, needle, artists, albums);
    }
    aka_lib_free(artists);
    return albums;
}

// The albums whose album artist, or one of whose track artists, is `needle`.
static esp_err_t albums_of(page_t *page, const char *needle)
{
    uint8_t *albums = aka_lib_albums_by(page->index, needle);
    if (albums == NULL) {
        return ESP_ERR_NO_MEM;
    }
    for (uint32_t i = 0; i < page->index->header->album_count; i++) {
        if (albums[i]) {
            add_album(page, i);
        }
    }
    aka_lib_free(albums);
    return ESP_OK;
}

// ---- search ----

#define SKIP_MAX UINT8_MAX

// Horspool's search. strstr() sets itself up anew on each call, and looking at
// every byte of 20000 titles takes too long: this is set up once a query and
// steps over most of them.
typedef struct {
    const uint8_t *needle;
    size_t length;
    uint8_t skip[256]; // how far to move for the byte at the end of the window
} finder_t;

static void finder_init(finder_t *finder, const char *needle)
{
    const size_t length = strlen(needle);
    finder->needle = (const uint8_t *)needle;
    finder->length = length;
    memset(finder->skip, length < SKIP_MAX ? (int)length : SKIP_MAX, sizeof(finder->skip));
    for (size_t i = 0; i + 1 < length; i++) {
        const size_t left = length - 1 - i;
        finder->skip[finder->needle[i]] = (uint8_t)(left < SKIP_MAX ? left : SKIP_MAX);
    }
}

static bool holds(const finder_t *finder, const char *text, size_t text_length)
{
    const size_t length = finder->length;
    if (length == 0) {
        return true;
    }
    const uint8_t *bytes = (const uint8_t *)text;
    if (length == 1) {
        return memchr(bytes, finder->needle[0], text_length) != NULL;
    }
    const uint8_t last = finder->needle[length - 1];
    for (size_t i = length - 1; i < text_length; i += finder->skip[bytes[i]]) {
        if (bytes[i] == last && memcmp(bytes + i + 1 - length, finder->needle, length - 1) == 0) {
            return true;
        }
    }
    return false;
}

static void search_tracks(page_t *page, const finder_t *finder, const uint8_t *albums,
                          const uint8_t *artists)
{
    const uint8_t *at = page->index->search;
    for (uint32_t i = 0; i < page->index->header->track_count; i++) {
        aka_lib_search_t entry;
        memcpy(&entry, at, sizeof(entry));
        const char *title = (const char *)at + sizeof(entry);
        if (albums[entry.album] || artists[entry.artist] || holds(finder, title, entry.length)) {
            add_track(page, i);
        }
        at = (const uint8_t *)title + entry.length + 1;
    }
}

static esp_err_t search(page_t *page, const char *needle)
{
    const aka_lib_index_t *index = page->index;
    uint8_t *albums = flags(index->header->album_count);
    uint8_t *artists = flags(index->header->artist_count);
    const bool ok = albums != NULL && artists != NULL;
    if (ok) {
        finder_t finder;
        finder_init(&finder, needle);
        for (uint32_t i = 0; i < index->header->album_count; i++) {
            const char *name = index->folded + index->album_folded[i];
            albums[i] = holds(&finder, name, strlen(name));
        }
        for (uint32_t i = 0; i < index->header->artist_count; i++) {
            const char *name = index->folded + index->artist_folded[i];
            artists[i] = holds(&finder, name, strlen(name));
        }
        search_tracks(page, &finder, albums, artists);
    }
    aka_lib_free(albums);
    aka_lib_free(artists);
    return ok ? ESP_OK : ESP_ERR_NO_MEM;
}

// ---- folders ----

// The path below the card's root: without the mount point and without slashes
// at the ends.
static bool below_root(const char *root, const char *path, char *out, size_t out_size)
{
    const size_t root_length = strlen(root);
    if (strncmp(path, root, root_length) == 0
        && (path[root_length] == '/' || path[root_length] == '\0')) {
        path += root_length;
    }
    while (*path == '/') {
        path++;
    }
    size_t length = strlen(path);
    while (length > 0 && path[length - 1] == '/') {
        length--;
    }
    if (length >= out_size) {
        return false;
    }
    memcpy(out, path, length);
    out[length] = '\0';
    return true;
}

// The first folder that does not sort before `path`.
static uint32_t folder_at(const aka_lib_index_t *index, const char *path)
{
    uint32_t low = 0;
    uint32_t high = index->header->folder_count;
    while (low < high) {
        const uint32_t middle = low + (high - low) / 2;
        if (aka_lib_path_compare(index->pool + index->folders[middle].path, path) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

static void add_folder(page_t *page, uint32_t id, const char *path, size_t name_at)
{
    aka_library_item_t *item = next_item(page, AKA_LIBRARY_ITEM_FOLDER, id);
    if (item != NULL) {
        item->tracks = page->index->folders[id].total;
        aka_lib_copy_text(item->name, sizeof(item->name), path + name_at);
        snprintf(item->path, sizeof(item->path), "%s/%s", page->root, path);
    }
}

// The folders directly in folders[id], which follow it.
static void add_subfolders(page_t *page, uint32_t id)
{
    const aka_lib_index_t *index = page->index;
    const char *parent = index->pool + index->folders[id].path;
    const size_t length = strlen(parent);
    const size_t name_at = length > 0 ? length + 1 : 0;
    for (uint32_t i = id + 1; i < index->header->folder_count; i++) {
        const char *path = index->pool + index->folders[i].path;
        if (length > 0 && (strncmp(path, parent, length) != 0 || path[length] != '/')) {
            break;
        }
        if (strchr(path + name_at, '/') == NULL) {
            add_folder(page, i, path, name_at);
        }
    }
}

static esp_err_t folder(page_t *page, const char *text)
{
    char path[AKA_LIBRARY_PATH_BYTES];
    if (!below_root(page->root, text, path, sizeof(path))) {
        return ESP_ERR_NOT_FOUND;
    }
    const aka_lib_index_t *index = page->index;
    const uint32_t id = folder_at(index, path);
    if (id >= index->header->folder_count
        || aka_lib_path_compare(index->pool + index->folders[id].path, path) != 0) {
        // A card without any audio has not even the root folder.
        return path[0] == '\0' ? ESP_OK : ESP_ERR_NOT_FOUND;
    }
    add_subfolders(page, id);
    const aka_lib_folder_t *f = &index->folders[id];
    for (uint32_t i = 0; i < f->count; i++) {
        add_track(page, index->folder_order[f->first + i]);
    }
    return ESP_OK;
}

// ----

static esp_err_t with_needle(page_t *page, const char *text,
                             esp_err_t (*run)(page_t *page, const char *needle))
{
    char *needle = aka_lib_alloc(strlen(text) + 1);
    if (needle == NULL) {
        return ESP_ERR_NO_MEM;
    }
    aka_lib_fold(needle, text);
    const esp_err_t err = run(page, needle);
    aka_lib_free(needle);
    return err;
}

static esp_err_t run(page_t *page, const aka_library_query_t *query)
{
    const aka_lib_header_t *h = page->index->header;
    switch (query->kind) {
    case AKA_LIBRARY_ARTISTS: add_all(page, 0, h->artist_count, add_artist); return ESP_OK;
    case AKA_LIBRARY_ALBUMS:
        if (query->text != NULL) {
            return with_needle(page, query->text, albums_of);
        }
        add_all(page, 0, h->album_count, add_album);
        return ESP_OK;
    case AKA_LIBRARY_TRACKS:
        if (query->album_id >= h->album_count) {
            return ESP_ERR_NOT_FOUND;
        }
        add_all(page, page->index->albums[query->album_id].first,
                page->index->albums[query->album_id].count, add_track);
        return ESP_OK;
    case AKA_LIBRARY_GENRES: add_all(page, 0, h->genre_count, add_genre); return ESP_OK;
    case AKA_LIBRARY_FOLDER:
        return query->text != NULL ? folder(page, query->text) : ESP_ERR_INVALID_ARG;
    case AKA_LIBRARY_SEARCH:
        return query->text != NULL ? with_needle(page, query->text, search) : ESP_ERR_INVALID_ARG;
    default: return ESP_ERR_INVALID_ARG;
    }
}

esp_err_t aka_lib_run_query(const aka_lib_index_t *index, const char *root,
                            const aka_library_query_t *query, aka_library_item_t *items,
                            size_t max_items, aka_library_result_t *result)
{
    page_t page = {
        .index = index,
        .root = root,
        .items = items,
        .max_items = max_items < AKA_LIBRARY_PAGE ? max_items : AKA_LIBRARY_PAGE,
        .offset = query->offset,
    };
    const esp_err_t err = run(&page, query);
    *result = (aka_library_result_t){.count = page.count, .total = page.total};
    return err;
}
