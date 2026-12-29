// The music library: the audio files on the card and their tags, indexed in
// /sdcard/.aka/library.idx and held in PSRAM while the card is in. A component
// that uses it lists aka_library in its PRIV_REQUIRES.
//
// The index is loaded at boot and when a card is mounted. It is built by a low
// priority task: when there is none to load, and on aka_library_scan_start().
// Queries copy what they return, so a rescan cannot pull a result away; the ids
// in it are only good until the next scan.
//
// Every function is safe to call from any task.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define AKA_LIBRARY_PAGE 50        // results of one query at most
#define AKA_LIBRARY_NAME_BYTES 128 // with the NUL; longer text is cut
#define AKA_LIBRARY_PATH_BYTES 512 // longer files are left out of the library

typedef enum {
    AKA_LIBRARY_ARTISTS, // every artist
    AKA_LIBRARY_ALBUMS,  // every album, or those of the artist `text`
    AKA_LIBRARY_TRACKS,  // the tracks of the album `album_id`
    AKA_LIBRARY_GENRES,  // every genre
    AKA_LIBRARY_FOLDER,  // the folders, then the tracks, in the folder `text`
    AKA_LIBRARY_SEARCH,  // tracks whose title, artist or album holds `text`
} aka_library_query_kind_t;

typedef struct {
    aka_library_query_kind_t kind;
    // ALBUMS: an artist name or NULL. FOLDER: "/sdcard/...", or the path below
    // /sdcard, "" for the card itself. SEARCH: the text. Matching ignores case,
    // and accents of Latin letters.
    const char *text;
    uint32_t album_id; // TRACKS
    uint32_t offset;   // results to skip
} aka_library_query_t;

typedef enum {
    AKA_LIBRARY_ITEM_ARTIST,
    AKA_LIBRARY_ITEM_ALBUM,
    AKA_LIBRARY_ITEM_GENRE,
    AKA_LIBRARY_ITEM_FOLDER,
    AKA_LIBRARY_ITEM_TRACK,
} aka_library_item_kind_t;

typedef struct {
    aka_library_item_kind_t kind;
    uint32_t id;     // of the artist, album, genre, folder or track
    uint32_t tracks; // how many an artist, album, genre or folder holds
    uint16_t disc;   // of a track; 0 if unknown
    uint16_t track;  // of a track; 0 if unknown
    uint16_t year;   // of a track; 0 if unknown
    uint32_t duration_ms;                // of a track; 0 if unknown
    char name[AKA_LIBRARY_NAME_BYTES];   // of the artist, ... or the track title
    char artist[AKA_LIBRARY_NAME_BYTES]; // of a track or an album
    char album[AKA_LIBRARY_NAME_BYTES];  // of a track
    char path[AKA_LIBRARY_PATH_BYTES];   // of a track or a folder
} aka_library_item_t; // large: keep arrays of it in PSRAM

typedef struct {
    size_t count; // items written
    size_t total; // matches there are, whatever the offset
} aka_library_result_t;

#define AKA_LIBRARY_LETTER_BYTES 5 // one character with the NUL

typedef struct {
    size_t index;                          // of an entry in the list of the query
    char letter[AKA_LIBRARY_LETTER_BYTES]; // what it is listed under: a capital or "#"
} aka_library_letter_t;

typedef struct {
    bool loaded;
    bool scanning;
    uint32_t tracks;
    uint32_t albums;
    uint32_t artists;
    uint32_t genres;
    uint32_t folders;
    size_t memory_bytes; // held by the loaded index
} aka_library_stats_t;

// Writes up to `max_items` results, at most AKA_LIBRARY_PAGE, and logs
// "lib: query=<name> results=<n> ms=<n>".
// ESP_ERR_INVALID_STATE: no index is loaded. ESP_ERR_NOT_FOUND: no such album
// or folder. ESP_ERR_INVALID_ARG, ESP_ERR_NO_MEM.
esp_err_t aka_library_query(const aka_library_query_t *query, aka_library_item_t *items,
                            size_t max_items, aka_library_result_t *result);

// Jumping from letter to letter in an alphabetical list: ARTISTS, ALBUMS,
// GENRES, or every track (SEARCH with the text ""), which are in the order of
// their albums and so listed under their album's letter. The offset of `query`
// does not count. `step` 0: the letter of the entry `at`. Above 0: the next
// letter that the list has, below 0: the one before. At the last or first
// letter: the same as 0. The index is that of the letter's first entry. An
// accented Latin letter is its base letter, a leading "The " of an artist or
// album does not count, and digits, signs and other scripts than Latin and
// Cyrillic are "#". An `at` past the end counts as the last entry. Reads none
// of the entries in between, and logs "lib: letter=<c> at=<n> ms=<n>".
// ESP_ERR_NOT_SUPPORTED: a list that has no letters. ESP_ERR_NOT_FOUND: an
// empty one. ESP_ERR_INVALID_STATE, ESP_ERR_INVALID_ARG, ESP_ERR_NO_MEM.
esp_err_t aka_library_letter(const aka_library_query_t *query, size_t at, int step,
                             aka_library_letter_t *out);

esp_err_t aka_library_get_stats(aka_library_stats_t *out);

// Starts a scan in the background; only changed files are read again. ESP_OK
// also if one is already running. ESP_ERR_NOT_FOUND: no card. ESP_ERR_NO_MEM.
esp_err_t aka_library_scan_start(void);

// Waits until no scan is running or pending and returns how the last one ended:
// ESP_OK, ESP_ERR_INVALID_STATE (aborted), or another error.
esp_err_t aka_library_scan_wait(void);

// Stops a running scan, deletes the index file and forgets the index.
// ESP_FAIL: the file could not be deleted.
esp_err_t aka_library_clear(void);
