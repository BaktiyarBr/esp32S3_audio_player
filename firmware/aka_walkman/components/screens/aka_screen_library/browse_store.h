// The favourites and playlist files on the card. Plain C over POSIX file calls,
// tested on the host. Every function may be called from any task.
//
// Favourites: <root>/.aka/fav.txt, one absolute path per line.
// Playlists: <root>/Playlists/<name>.m3u8, paths relative to the file.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "aka_queue.h"
#include "esp_err.h"

#define AKA_BROWSE_PATH_BYTES AKA_QUEUE_PATH_MAX // with the NUL
#define AKA_BROWSE_NAME_BYTES 128                // of a playlist, with the NUL
#define AKA_BROWSE_PLAYLISTS_MAX 256

// Copies what fits, cut between UTF-8 characters.
void aka_browse_copy(char *out, size_t size, const char *text);

// ---- lines of a text file (browse_lines.c) ----

// Call these three with the store's lock held (aka_browse_port_lock()).

// A line without its line end and byte order mark.
typedef void (*aka_browse_line_fn)(void *ctx, const char *line);
typedef bool (*aka_browse_keep_fn)(void *ctx, const char *line);

// A power cut between removing the old file and renaming the new one leaves
// only the new one, which is complete: this puts it in its place. Reading and
// rewriting do it themselves.
void aka_browse_lines_recover(const char *path);
// Calls `fn` for every line. A missing file has none. ESP_FAIL, ESP_ERR_NO_MEM.
esp_err_t aka_browse_lines_read(const char *path, aka_browse_line_fn fn, void *ctx);
// Writes the file again with the lines `keep` wants (NULL: all), then `add`
// (NULL: nothing). The new file replaces the old one only when it is complete.
esp_err_t aka_browse_lines_rewrite(const char *path, aka_browse_keep_fn keep, void *ctx,
                                   const char *add);

// ESP_OK for a file on the card that a list can hold. ESP_ERR_INVALID_ARG,
// ESP_ERR_INVALID_SIZE, ESP_ERR_NOT_FOUND.
esp_err_t aka_browse_check_file(const char *path);

// ---- favourites (browse_fav.c) ----

// ESP_OK also if it is one already. ESP_ERR_INVALID_ARG: not a file path on the
// card. ESP_ERR_INVALID_SIZE: too long. ESP_ERR_NOT_FOUND: no such file.
esp_err_t aka_browse_fav_add(const char *path);
// ESP_ERR_NOT_FOUND: it is not a favourite.
esp_err_t aka_browse_fav_remove(const char *path);
bool aka_browse_fav_has(const char *path);
// Every favourite in the order added. `fn` must not call the store.
esp_err_t aka_browse_fav_each(aka_browse_line_fn fn, void *ctx);

// ---- playlists (browse_playlists.c) ----

// A name must make a file name on FAT. ESP_ERR_INVALID_ARG if it does not.
// ESP_ERR_INVALID_STATE: there is one of that name.
esp_err_t aka_browse_pl_create(const char *name);
// Also the errors of aka_browse_fav_add(); ESP_ERR_NOT_FOUND: no such playlist
// or file.
esp_err_t aka_browse_pl_add(const char *name, const char *path);
// The entry with this index, from 0. ESP_ERR_NOT_FOUND.
esp_err_t aka_browse_pl_remove(const char *name, size_t index);
esp_err_t aka_browse_pl_rename(const char *from, const char *to);
esp_err_t aka_browse_pl_delete(const char *name);
// The absolute path of every entry, in order. `fn` must not call the store.
esp_err_t aka_browse_pl_each(const char *name, aka_browse_line_fn fn, void *ctx);
// "Playlist <n>" with the lowest n that is free.
void aka_browse_pl_default_name(char *out, size_t size);

typedef struct {
    char (*names)[AKA_BROWSE_NAME_BYTES];
    size_t count;
} aka_browse_names_t;

// The playlists, sorted by name; free with aka_browse_names_free().
esp_err_t aka_browse_pl_list(aka_browse_names_t *out);
void aka_browse_names_free(aka_browse_names_t *names);
