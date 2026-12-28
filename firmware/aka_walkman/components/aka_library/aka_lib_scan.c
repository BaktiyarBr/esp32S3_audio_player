// Walks the card, reads the tags of new and changed files and writes the index.
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "aka_lib_priv.h"
#include "aka_tags.h"
#include "esp_log.h"
#include "esp_timer.h"

#define US_PER_MS 1000
#define UNKNOWN "Unknown"
#define FULL_PATH_BYTES AKA_LIBRARY_PATH_BYTES

// What the player is for, whether or not its decoder is built in yet.
static const char *const AUDIO_EXTENSIONS[] = {
    "mp3",  "flac", "wav", "wave", "aif", "aiff", "aifc", "m4a", "m4b", "mp4", "aac",
    "alac", "ogg",  "oga", "opus", "mka", "ape",  "wv",   "wma", "dsf", "dff",
};

typedef struct {
    const char *root;
    const aka_lib_index_t *previous; // or NULL
    const aka_lib_scan_hooks_t *hooks;
    aka_lib_builder_t *builder;
    aka_lib_map_t old_files; // (folder, file) to the track of `previous`
    aka_lib_vec_t paths;     // folders to visit: their paths, NUL terminated
    aka_tags_t tags;         // of the file at hand
    uint32_t matched;        // files that `previous` knows
    uint32_t read;           // files whose tags were read
    uint32_t unchanged;
    uint32_t failed;         // files and folders that could not be read
    bool full;
} scan_t;

typedef struct {
    const aka_lib_index_t *index;
    const char *folder;
    const char *file;
} file_key_t;

static bool same_file(const void *ctx, uint32_t id)
{
    const file_key_t *key = ctx;
    const aka_lib_track_t *t = &key->index->tracks[id];
    return strcmp(key->index->pool + t->file, key->file) == 0
           && strcmp(key->index->pool + key->index->folders[t->folder].path, key->folder) == 0;
}

static uint32_t file_hash(const char *folder, const char *file)
{
    return aka_lib_hash_text(aka_lib_hash_text(AKA_LIB_HASH_SEED, folder), file);
}

static esp_err_t index_previous(scan_t *scan)
{
    const aka_lib_index_t *old = scan->previous;
    for (uint32_t i = 0; old != NULL && i < old->header->track_count; i++) {
        const aka_lib_track_t *t = &old->tracks[i];
        const uint32_t hash = file_hash(old->pool + old->folders[t->folder].path,
                                        old->pool + t->file);
        if (!aka_lib_map_put(&scan->old_files, hash, i)) {
            return ESP_ERR_NO_MEM;
        }
    }
    return ESP_OK;
}

static bool is_audio(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (dot == NULL) {
        return false;
    }
    for (size_t i = 0; i < sizeof(AUDIO_EXTENSIONS) / sizeof(AUDIO_EXTENSIONS[0]); i++) {
        if (strcasecmp(dot + 1, AUDIO_EXTENSIONS[i]) == 0) {
            return true;
        }
    }
    return false;
}

// Hidden entries, the index itself among them, and what Windows keeps for
// itself: deleted files are no part of a library.
static bool is_skipped(const char *name)
{
    return name[0] == '.' || strcasecmp(name, "$RECYCLE.BIN") == 0
           || strcasecmp(name, "System Volume Information") == 0;
}

static const char *or_else(const char *text, const char *fallback)
{
    return text[0] != '\0' ? text : fallback;
}

// The file name without its extension, cut to fit a title. The extension goes
// first: cutting a long name first would leave an earlier dot to be taken for it.
static void title_of(const char *name, char title[AKA_LIBRARY_NAME_BYTES])
{
    char stem[FULL_PATH_BYTES];
    aka_lib_copy_text(stem, sizeof(stem), name);
    char *dot = strrchr(stem, '.');
    if (dot != NULL && dot != stem) {
        *dot = '\0';
    }
    aka_lib_copy_text(title, AKA_LIBRARY_NAME_BYTES, stem);
}

// The entry for a file from its tags: title from the file name and Unknown
// where there is none.
static void entry_from_tags(aka_lib_entry_t *entry, const aka_tags_t *tags, const char *name,
                            char title[AKA_LIBRARY_NAME_BYTES])
{
    title_of(name, title);
    entry->title = or_else(tags->title, title);
    entry->artist = or_else(tags->artist, UNKNOWN);
    entry->album = or_else(tags->album, UNKNOWN);
    entry->album_artist = or_else(tags->album_artist, entry->artist);
    entry->genre = or_else(tags->genre, UNKNOWN);
    entry->duration_ms = tags->duration_ms;
    entry->disc = tags->disc;
    entry->track = tags->track;
    entry->year = tags->year;
}

static void entry_from_previous(aka_lib_entry_t *entry, const aka_lib_index_t *old, uint32_t id)
{
    const aka_lib_track_t *t = &old->tracks[id];
    entry->title = old->pool + t->title;
    entry->artist = old->pool + old->artists[t->artist].name;
    entry->album = old->pool + old->albums[t->album].name;
    entry->album_artist = old->pool + old->albums[t->album].artist;
    entry->genre = old->pool + old->genres[t->genre].name;
    entry->duration_ms = t->duration_ms;
    entry->disc = t->disc;
    entry->track = t->track;
    entry->year = t->year;
}

// Whether the card is still there after a failed read. ESP_ERR_INVALID_STATE if
// not.
static esp_err_t after_failure(scan_t *scan, const char *path)
{
    if (!scan->hooks->card_alive(scan->hooks->ctx)) {
        return ESP_ERR_INVALID_STATE;
    }
    scan->failed++;
    ESP_LOGW(AKA_LIB_TAG, "cannot read %s", path);
    return ESP_OK;
}

// Reads the tags of a file into `entry`. A file that cannot be read is listed
// by its name and read again next time.
static esp_err_t read_entry(scan_t *scan, const char *path, aka_lib_entry_t *entry,
                            char title[AKA_LIBRARY_NAME_BYTES])
{
    scan->read++;
    const esp_err_t err = aka_tags_read(path, &scan->tags);
    if (err != ESP_OK) {
        const esp_err_t gone = after_failure(scan, path);
        if (gone != ESP_OK) {
            return gone;
        }
        entry->mtime = 0;
    }
    entry_from_tags(entry, &scan->tags, entry->file, title); // all zero on an error
    return ESP_OK;
}

static esp_err_t add_file(scan_t *scan, const char *folder, const char *name, const char *path,
                          const struct stat *info)
{
    aka_lib_entry_t entry = {.folder = folder,
                             .file = name,
                             .size = (uint32_t)info->st_size,
                             .mtime = (uint32_t)info->st_mtime};
    const file_key_t key = {.index = scan->previous, .folder = folder, .file = name};
    uint32_t id = 0;
    const bool known = aka_lib_map_find(&scan->old_files, file_hash(folder, name), same_file, &key,
                                        &id);
    scan->matched += known;
    char title[AKA_LIBRARY_NAME_BYTES];
    if (known && entry.mtime != 0 && scan->previous->tracks[id].mtime == entry.mtime
        && scan->previous->tracks[id].size == entry.size) {
        entry_from_previous(&entry, scan->previous, id);
        scan->unchanged++;
    } else {
        const esp_err_t err = read_entry(scan, path, &entry, title);
        if (err != ESP_OK) {
            return err;
        }
    }
    const esp_err_t err = aka_lib_builder_add(scan->builder, &entry);
    if (err == ESP_ERR_INVALID_SIZE) {
        scan->full = true;
        ESP_LOGW(AKA_LIB_TAG, "index full tracks=%" PRIu32, scan->read + scan->unchanged - 1);
        return ESP_OK;
    }
    return err;
}

static esp_err_t push_folder(scan_t *scan, const char *path)
{
    const size_t bytes = strlen(path) + 1;
    char *end = aka_lib_vec_add(&scan->paths, bytes);
    if (end == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memcpy(end, path, bytes);
    return ESP_OK;
}

// One directory entry. `folder` is the path below the root of the directory.
static esp_err_t visit(scan_t *scan, const char *folder, const struct dirent *found)
{
    const char *name = found->d_name;
    const bool listed = found->d_type == DT_DIR;
    if (is_skipped(name) || (!listed && found->d_type != DT_UNKNOWN && !is_audio(name))) {
        return ESP_OK;
    }
    char below[FULL_PATH_BYTES];
    char path[FULL_PATH_BYTES];
    const int length = snprintf(below, sizeof(below), "%s%s%s", folder,
                                folder[0] != '\0' ? "/" : "", name);
    if (length >= (int)sizeof(below) || !aka_lib_join(path, sizeof(path), scan->root, below)) {
        ESP_LOGW(AKA_LIB_TAG, "path too long, skipped: %s", name);
        return ESP_OK;
    }
    if (listed) {
        return push_folder(scan, below);
    }
    // Right after readdir(), FatFs answers this without searching the folder.
    struct stat info;
    if (stat(path, &info) != 0) {
        return after_failure(scan, path);
    }
    if (S_ISDIR(info.st_mode)) {
        return push_folder(scan, below);
    }
    return is_audio(name) ? add_file(scan, folder, name, path, &info) : ESP_OK;
}

// ESP_ERR_INVALID_STATE: aborted. A folder that cannot be read is passed over,
// unless it is the root.
static esp_err_t walk_folder(scan_t *scan, const char *folder)
{
    char path[FULL_PATH_BYTES];
    DIR *dir = aka_lib_join(path, sizeof(path), scan->root, folder) ? opendir(path) : NULL;
    if (dir == NULL) {
        return folder[0] == '\0' ? ESP_ERR_INVALID_STATE : after_failure(scan, path);
    }
    esp_err_t err = ESP_OK;
    while (err == ESP_OK && !scan->full) {
        if (scan->hooks->cancelled(scan->hooks->ctx)) {
            err = ESP_ERR_INVALID_STATE;
            break;
        }
        errno = 0; // readdir() sets it only on failure
        const struct dirent *found = readdir(dir);
        if (found == NULL) {
            if (errno != 0) {
                err = folder[0] == '\0' ? ESP_ERR_INVALID_STATE : after_failure(scan, path);
            }
            break;
        }
        err = visit(scan, folder, found);
        scan->hooks->pause(scan->hooks->ctx);
    }
    closedir(dir);
    return err;
}

static esp_err_t walk(scan_t *scan)
{
    esp_err_t err = push_folder(scan, "");
    for (size_t at = 0; err == ESP_OK && !scan->full && at < scan->paths.used;) {
        char folder[FULL_PATH_BYTES];
        // A copy: visiting adds to the list, which may move it.
        aka_lib_copy_text(folder, sizeof(folder), (const char *)scan->paths.data + at);
        at += strlen(folder) + 1;
        err = walk_folder(scan, folder);
    }
    return err;
}

// Walks the card into an index image.
static esp_err_t build(scan_t *scan, uint8_t **image, size_t *bytes)
{
    scan->builder = aka_lib_builder_new();
    esp_err_t err = scan->builder != NULL ? index_previous(scan) : ESP_ERR_NO_MEM;
    if (err == ESP_OK) {
        err = walk(scan);
    }
    if (err == ESP_OK) {
        err = aka_lib_builder_finish(scan->builder, image, bytes);
    }
    aka_lib_builder_free(scan->builder);
    aka_lib_map_free(&scan->old_files);
    aka_lib_vec_free(&scan->paths);
    return err;
}

// Writes the image to the card. A card that is there but cannot be written
// still gets the index in memory.
static esp_err_t store(scan_t *scan, const uint8_t *image, size_t bytes)
{
    if (scan->hooks->cancelled(scan->hooks->ctx)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (aka_lib_index_write(scan->root, image, bytes) == ESP_OK) {
        return ESP_OK;
    }
    if (!scan->hooks->card_alive(scan->hooks->ctx)) {
        return ESP_ERR_INVALID_STATE;
    }
    ESP_LOGW(AKA_LIB_TAG, "index not saved");
    return ESP_OK;
}

static void report(const scan_t *scan, const aka_lib_index_t *index, int64_t started)
{
    const uint32_t before = scan->previous != NULL ? scan->previous->header->track_count : 0;
    ESP_LOGI(AKA_LIB_TAG,
             "scan read=%" PRIu32 " unchanged=%" PRIu32 " removed=%" PRIu32 " failed=%" PRIu32,
             scan->read, scan->unchanged, before - scan->matched, scan->failed);
    const uint32_t ms = (uint32_t)((esp_timer_get_time() - started) / US_PER_MS);
    ESP_LOGI(AKA_LIB_TAG,
             "scan done tracks=%" PRIu32 " albums=%" PRIu32 " artists=%" PRIu32 " scan_ms=%" PRIu32,
             index->header->track_count, index->header->album_count, index->header->artist_count,
             ms);
}

esp_err_t aka_lib_scan(const char *root, const aka_lib_index_t *previous,
                       const aka_lib_scan_hooks_t *hooks, aka_lib_index_t **out)
{
    *out = NULL;
    const int64_t started = esp_timer_get_time();
    scan_t *scan = aka_lib_alloc(sizeof(*scan));
    if (scan == NULL) {
        return ESP_ERR_NO_MEM;
    }
    *scan = (scan_t){.root = root, .previous = previous, .hooks = hooks};
    uint8_t *image = NULL;
    size_t bytes = 0;
    esp_err_t err = build(scan, &image, &bytes);
    if (err == ESP_OK) {
        err = store(scan, image, bytes);
        if (err == ESP_OK) {
            err = aka_lib_index_open(image, bytes, out); // takes the image
        } else {
            aka_lib_free(image);
        }
    }
    if (err == ESP_OK) {
        report(scan, *out, started);
    } else if (err == ESP_ERR_INVALID_STATE) {
        ESP_LOGW(AKA_LIB_TAG, "scan aborted");
    } else {
        ESP_LOGE(AKA_LIB_TAG, "scan failed rc=%s", esp_err_to_name(err));
    }
    aka_lib_free(scan);
    return err;
}
