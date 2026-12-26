// Filling the queue from a list.
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "aka_player.h"
#include "browse_play.h"
#include "browse_port.h"
#include "esp_log.h"

static const char *const TAG = "browse";

static bool is_file(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0 && S_ISREG(info.st_mode);
}

static esp_err_t entry_for(const char *path, aka_queue_entry_t *entry)
{
    *entry = (aka_queue_entry_t){0};
    if (strlen(path) >= sizeof(entry->path)) {
        return ESP_ERR_INVALID_SIZE;
    }
    aka_browse_copy(entry->path, sizeof(entry->path), path);
    return ESP_OK;
}

esp_err_t aka_browse_queue_track(const char *path, bool next)
{
    if (!is_file(path)) {
        return ESP_ERR_NOT_FOUND;
    }
    static aka_queue_entry_t entry; // UI task only; off its small stack
    const esp_err_t err = entry_for(path, &entry);
    if (err != ESP_OK) {
        return err;
    }
    return next ? aka_queue_insert_next(&entry) : aka_queue_append(&entry);
}

// Appends the tracks of one page. Favourites and playlists may name files that
// are gone; the library's are taken as they are. False once the queue is full.
static bool append_rows(const aka_library_item_t *items, size_t count, bool check)
{
    for (size_t i = 0; i < count; i++) {
        static aka_queue_entry_t entry;
        if (items[i].kind != AKA_LIBRARY_ITEM_TRACK) {
            continue;
        }
        if (entry_for(items[i].path, &entry) != ESP_OK) {
            ESP_LOGW(TAG, "not queued, path too long: %u bytes", (unsigned)strlen(items[i].path));
            continue;
        }
        if (check && !is_file(entry.path)) {
            continue;
        }
        if (aka_queue_append(&entry) != ESP_OK) {
            return false;
        }
    }
    return true;
}

static void append_rest(const aka_browse_query_t *query, size_t from, aka_library_item_t *items)
{
    const bool check = query->kind == AKA_BROWSE_FAVOURITES || query->kind == AKA_BROWSE_PLAYLIST;
    aka_library_result_t result = {0};
    size_t offset = from;
    do {
        if (aka_browse_fetch(query, offset, items, AKA_LIBRARY_PAGE, &result) != ESP_OK
            || !append_rows(items, result.count, check)) {
            return;
        }
        offset += result.count;
    } while (result.count > 0 && offset < result.total);
}

// The chosen track goes in and starts first, so that shuffle cannot put
// another one before it.
static esp_err_t play_from(const aka_browse_query_t *query, size_t index,
                           aka_library_item_t *items)
{
    aka_library_result_t result = {0};
    esp_err_t err = aka_browse_fetch(query, index, items, 1, &result);
    if (err != ESP_OK) {
        return err;
    }
    if (result.count == 0 || items[0].kind != AKA_LIBRARY_ITEM_TRACK || !is_file(items[0].path)) {
        return ESP_ERR_NOT_FOUND;
    }
    static aka_queue_entry_t first;
    err = entry_for(items[0].path, &first);
    if (err != ESP_OK) {
        return err;
    }
    aka_queue_clear();
    err = aka_queue_append(&first);
    if (err != ESP_OK) {
        return err;
    }
    err = aka_player_play_queue();
    append_rest(query, index + 1, items); // also if it did not start
    return err;
}

esp_err_t aka_browse_play_list(const aka_browse_query_t *query, size_t index)
{
    aka_library_item_t *items = aka_browse_port_alloc(AKA_LIBRARY_PAGE * sizeof(*items));
    if (items == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t err = play_from(query, index, items);
    aka_browse_port_free(items);
    return err;
}

// Whether the album with this id holds the file.
static bool holds(uint32_t album_id, const char *path, aka_library_item_t *items)
{
    const aka_browse_query_t query = {.kind = AKA_BROWSE_ALBUM_TRACKS, .album_id = album_id};
    aka_library_result_t result = {0};
    size_t offset = 0;
    do {
        if (aka_browse_fetch(&query, offset, items, AKA_LIBRARY_PAGE, &result) != ESP_OK) {
            return false;
        }
        for (size_t i = 0; i < result.count; i++) {
            if (strcasecmp(items[i].path, path) == 0) {
                return true;
            }
        }
        offset += result.count;
    } while (result.count > 0 && offset < result.total);
    return false;
}

// The id of the track's album, among those of its artist. Two albums may have
// one name, so the one that holds the file is taken.
static esp_err_t find_album(const aka_library_item_t *track, aka_library_item_t *albums,
                            aka_library_item_t *tracks, uint32_t *id)
{
    const aka_browse_query_t query = {.kind = AKA_BROWSE_ARTIST_ALBUMS, .text = track->artist};
    aka_library_result_t result = {0};
    size_t offset = 0;
    do {
        const esp_err_t err =
            aka_browse_fetch(&query, offset, albums, AKA_LIBRARY_PAGE, &result);
        if (err != ESP_OK) {
            return err;
        }
        for (size_t i = 0; i < result.count; i++) {
            if (strcmp(albums[i].name, track->album) == 0
                && holds(albums[i].id, track->path, tracks)) {
                *id = albums[i].id;
                return ESP_OK;
            }
        }
        offset += result.count;
    } while (result.count > 0 && offset < result.total);
    return ESP_ERR_NOT_FOUND;
}

esp_err_t aka_browse_play_album(const aka_library_item_t *track)
{
    aka_library_item_t *albums = aka_browse_port_alloc(AKA_LIBRARY_PAGE * sizeof(*albums));
    aka_library_item_t *tracks = aka_browse_port_alloc(AKA_LIBRARY_PAGE * sizeof(*tracks));
    esp_err_t err = albums != NULL && tracks != NULL ? ESP_OK : ESP_ERR_NO_MEM;
    uint32_t id = 0;
    if (err == ESP_OK) {
        err = find_album(track, albums, tracks, &id);
    }
    if (err == ESP_OK) {
        const aka_browse_query_t query = {.kind = AKA_BROWSE_ALBUM_TRACKS, .album_id = id};
        err = play_from(&query, 0, tracks);
    }
    aka_browse_port_free(albums);
    aka_browse_port_free(tracks);
    return err;
}
