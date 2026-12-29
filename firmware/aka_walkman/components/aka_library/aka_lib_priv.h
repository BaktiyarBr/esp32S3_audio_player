// Shared inside aka_library. Everything but aka_lib_task.c and aka_lib_console.c
// is plain C over POSIX file calls, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_library.h"
#include "esp_err.h"

#define AKA_LIB_TAG "lib"

#define AKA_LIB_DIR_NAME ".aka"
#define AKA_LIB_INDEX_NAME ".aka/library.idx"
#define AKA_LIB_TEMP_NAME ".aka/library.tmp"

// What the loaded index of a large library may take in PSRAM.
#define AKA_LIB_BUDGET_BYTES (4u * 1024 * 1024)

// ---- the index file ----
//
// Little endian, as the chip is: a header, then the arrays below in this order,
// then the string pool. A text field is the offset of a NUL terminated string in
// the pool. The arrays are in the order queries return them: artists, albums and
// genres by name, tracks by album, disc, number and title, folders by path.

#define AKA_LIB_MAGIC 0x58444c41u // "ALDX"
#define AKA_LIB_VERSION 1u

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t total_bytes; // of the file
    uint32_t crc32;       // of everything after the header
    uint32_t track_count;
    uint32_t album_count;
    uint32_t artist_count;
    uint32_t genre_count;
    uint32_t folder_count;
    uint32_t pool_bytes;
} aka_lib_header_t;

typedef struct {
    uint32_t title;
    uint32_t file; // name without the folder
    uint32_t size; // low 32 bits of the file size
    uint32_t mtime; // 0: read again at the next scan
    uint32_t duration_ms;
    uint32_t album;
    uint32_t artist;
    uint32_t folder;
    uint16_t genre;
    uint16_t disc;
    uint16_t track;
    uint16_t year;
} aka_lib_track_t;

typedef struct {
    uint32_t name;
    uint32_t artist; // the album artist, a text
    uint32_t first;  // track
    uint32_t count;
} aka_lib_album_t;

// An artist or a genre.
typedef struct {
    uint32_t name;
    uint32_t count; // tracks
} aka_lib_name_t;

typedef struct {
    uint32_t path;  // below the card's root, "" for the root
    uint32_t first; // in folder_order: the tracks right in this folder
    uint32_t count;
    uint32_t total; // tracks in it and in its subfolders
} aka_lib_folder_t;

// ---- memory ----

// PSRAM for everything the library keeps. NULL when there is none left.
void *aka_lib_alloc(size_t bytes);
void aka_lib_free(void *pointer);

// A growable array. Zero initialised is empty.
typedef struct {
    uint8_t *data;
    size_t used; // bytes
    size_t capacity;
} aka_lib_vec_t;

// `bytes` more at the end, or NULL (and the array unchanged).
void *aka_lib_vec_add(aka_lib_vec_t *vec, size_t bytes);
void aka_lib_vec_free(aka_lib_vec_t *vec);

// A hash table of numbers. The caller says what the number stands for.
typedef struct {
    uint32_t *slots; // pairs of hash and value + 1; 0 marks a free slot
    size_t capacity; // pairs, a power of two
    size_t used;
} aka_lib_map_t;

typedef bool (*aka_lib_match_fn)(const void *ctx, uint32_t value);

bool aka_lib_map_find(const aka_lib_map_t *map, uint32_t hash, aka_lib_match_fn match,
                      const void *ctx, uint32_t *value);
bool aka_lib_map_put(aka_lib_map_t *map, uint32_t hash, uint32_t value);
void aka_lib_map_free(aka_lib_map_t *map);

#define AKA_LIB_HASH_SEED 2166136261u
uint32_t aka_lib_hash(uint32_t seed, const void *data, size_t len);
uint32_t aka_lib_hash_text(uint32_t seed, const char *text);

// Stable sort of `ids`; `scratch` has room for as many.
typedef int (*aka_lib_compare_fn)(const void *ctx, uint32_t a, uint32_t b);
void aka_lib_sort(uint32_t *ids, size_t count, uint32_t *scratch, aka_lib_compare_fn compare,
                  const void *ctx);

// ---- text ----

// `text` in lower case and without the accents of Latin letters. Never longer
// than `text`, so strlen(text) + 1 bytes are enough. Returns the length.
size_t aka_lib_fold(char *out, const char *text);

// The key artists and albums sort by: folded, without a leading "The ".
const char *aka_lib_skip_the(const char *folded);

// Folder paths: letters in any case, and a folder before what is inside it.
int aka_lib_path_compare(const char *a, const char *b);

// Copies what fits, cut between characters.
void aka_lib_copy_text(char *out, size_t out_size, const char *text);

// ---- building an index ----

typedef struct aka_lib_builder aka_lib_builder_t;

typedef struct {
    const char *folder; // below the root, "" for the root
    const char *file;
    const char *title;
    const char *artist;
    const char *album;
    const char *album_artist;
    const char *genre;
    uint32_t size;
    uint32_t mtime;
    uint32_t duration_ms;
    uint16_t disc;
    uint16_t track;
    uint16_t year;
} aka_lib_entry_t;

aka_lib_builder_t *aka_lib_builder_new(void);
void aka_lib_builder_free(aka_lib_builder_t *builder);

// ESP_ERR_NO_MEM: PSRAM ran out. ESP_ERR_INVALID_SIZE: the track would take the
// index over AKA_LIB_BUDGET_BYTES and is left out.
esp_err_t aka_lib_builder_add(aka_lib_builder_t *builder, const aka_lib_entry_t *entry);

// The index file in memory, to be freed with aka_lib_free(). ESP_ERR_NO_MEM.
esp_err_t aka_lib_builder_finish(aka_lib_builder_t *builder, uint8_t **image, size_t *bytes);

// ---- a loaded index ----

// What search reads for one track, ahead of its folded title.
typedef struct {
    uint32_t album;
    uint32_t artist;
    uint16_t length; // of the folded title
} __attribute__((packed)) aka_lib_search_t;

typedef struct {
    uint8_t *image;
    size_t image_bytes;
    const aka_lib_header_t *header;
    const aka_lib_track_t *tracks;
    const aka_lib_album_t *albums;
    const aka_lib_name_t *artists;
    const aka_lib_name_t *genres;
    const aka_lib_folder_t *folders;
    const uint32_t *folder_order; // track ids
    const char *pool;
    // Made when loading, for search: for each track an aka_lib_search_t and
    // its folded title with a NUL, packed.
    uint8_t *search;
    // Folded album and artist names, and where each starts.
    char *folded;
    uint32_t *album_folded;
    uint32_t *artist_folded;
    // Where each letter begins in the three lists of names (aka_lib_letters.c).
    aka_lib_vec_t artist_letters;
    aka_lib_vec_t album_letters;
    aka_lib_vec_t genre_letters;
    size_t memory_bytes;
    int holders; // of the device: the index in use and the queries on it
} aka_lib_index_t;

// Checks `image` and makes an index of it. Takes over `image`, also on an error.
// ESP_ERR_INVALID_VERSION, ESP_ERR_INVALID_CRC (damaged), ESP_ERR_NO_MEM.
esp_err_t aka_lib_index_open(uint8_t *image, size_t bytes, aka_lib_index_t **out);
void aka_lib_index_free(aka_lib_index_t *index);

// The index file at `path`. Also ESP_ERR_NOT_FOUND and ESP_FAIL (read error).
esp_err_t aka_lib_index_read(const char *path, aka_lib_index_t **out);

// Writes `image` beside the index of the card at `root` and renames it over it,
// so that the index is never half written. ESP_FAIL.
esp_err_t aka_lib_index_write(const char *root, const uint8_t *image, size_t bytes);

// "<root>/<name>". False if it does not fit.
bool aka_lib_join(char *out, size_t out_size, const char *root, const char *name);

// ---- queries ----

// As aka_library_query(), on an index of the card mounted at `root`.
esp_err_t aka_lib_run_query(const aka_lib_index_t *index, const char *root,
                            const aka_library_query_t *query, aka_library_item_t *items,
                            size_t max_items, aka_library_result_t *result);

// One byte per album: whether the artist `needle`, folded, is its album artist
// or that of one of its tracks. NULL when there is no memory; free with
// aka_lib_free().
uint8_t *aka_lib_albums_by(const aka_lib_index_t *index, const char *needle);

// Lists where the letters begin, once the names are folded. ESP_ERR_NO_MEM.
esp_err_t aka_lib_make_letters(aka_lib_index_t *index);
// As aka_library_letter(), on a loaded index.
esp_err_t aka_lib_run_letter(const aka_lib_index_t *index, const aka_library_query_t *query,
                             size_t at, int step, aka_library_letter_t *out);

// ---- scanning ----

typedef struct {
    bool (*cancelled)(void *ctx);
    // After a read error: whether the card is still there. May take a while.
    bool (*card_alive)(void *ctx);
    void (*pause)(void *ctx); // between files, to let other tasks run
    void *ctx;
} aka_lib_scan_hooks_t;

// Scans the card mounted at `root`, reusing what `previous` (or NULL) has on
// unchanged files, writes the index file and returns the new index in *out.
// Logs "lib: scan done ..." or "lib: scan aborted". ESP_ERR_INVALID_STATE:
// aborted, the index file is as it was. ESP_ERR_NO_MEM.
esp_err_t aka_lib_scan(const char *root, const aka_lib_index_t *previous,
                       const aka_lib_scan_hooks_t *hooks, aka_lib_index_t **out);

// ---- the console command ----

typedef enum {
    AKA_LIB_CMD_QUERY,
    AKA_LIB_CMD_SCAN,
    AKA_LIB_CMD_STATS,
    AKA_LIB_CMD_CLEAR,
} aka_lib_command_kind_t;

typedef struct {
    aka_lib_command_kind_t kind;
    aka_library_query_t query;
    char text[AKA_LIBRARY_PATH_BYTES]; // query.text points here
} aka_lib_command_t;

// The arguments of `lib`, argv[0] being "lib". Words of a name, path or search
// text are joined with one space; "offset=<n>" at the end skips results.
// False if they make no command.
bool aka_lib_parse_command(int argc, char **argv, aka_lib_command_t *out);
