// Lyrics of the file that is heard: embedded ID3v2 SYLT or USLT, else the
// .lrc file beside it. A task of this component reads them in the background.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define AKA_LYRICS_LINE_CHARS 200 // of a line; more is cut off
#define AKA_LYRICS_LINE_BYTES (4 * AKA_LYRICS_LINE_CHARS + 1)
#define AKA_LYRICS_LINES_MAX 2000
#define AKA_LYRICS_FILE_BYTES_MAX (128 * 1024) // read of an .lrc file or a tag frame
#define AKA_LYRICS_COLUMNS 14                  // of a row of unsynced lyrics
// The session's position counts what is on its way to the DAC: the sound of it
// follows this much later (the DMA holds 20 to 87 ms, by the sample rate).
#define AKA_LYRICS_OUTPUT_DELAY_MS 50

typedef enum {
    AKA_LYRICS_NONE,
    AKA_LYRICS_SYLT,
    AKA_LYRICS_USLT,
    AKA_LYRICS_LRC,
} aka_lyrics_src_t;

typedef struct {
    uint32_t ms;      // when it starts; 0 in unsynced lyrics
    const char *text; // UTF-8
} aka_lyrics_line_t;

// The part of a line of unsynced lyrics that fills one row of the screen.
typedef struct {
    const char *text; // not terminated
    uint16_t bytes;
} aka_lyrics_row_t;

// The lyrics of one file. All zero: none.
typedef struct {
    aka_lyrics_src_t src;
    bool synced;
    size_t count;
    aka_lyrics_line_t *lines; // by time
    size_t row_count;         // unsynced only
    aka_lyrics_row_t *rows;
    char *arena; // the text of the lines
} aka_lyrics_t;

// ---------------- reading (no state of their own) ----------------

// The lyrics of the audio file at `path`; *out is all zero if there are none.
// Reads the card. ESP_ERR_NO_MEM, ESP_ERR_INVALID_ARG. One task at a time.
esp_err_t aka_lyrics_load(const char *path, aka_lyrics_t *out);
// The content of an .lrc file, UTF-8 or UTF-16 with a byte order mark.
esp_err_t aka_lyrics_parse_lrc(const uint8_t *data, size_t len, aka_lyrics_t *out);
void aka_lyrics_free(aka_lyrics_t *lyrics); // and zeroes it
// The line that is sung at `ms` in synced lyrics, -1 before the first one.
int aka_lyrics_line_at(const aka_lyrics_t *lyrics, uint32_t ms);
// "sylt", "uslt", "lrc" or "none".
const char *aka_lyrics_src_name(aka_lyrics_src_t src);

// ---------------- those of what plays ----------------

typedef struct {
    const aka_lyrics_t *lyrics; // all zero: none
    bool loading;
    bool playing;          // not paused
    uint32_t serial;       // changes with the lyrics
    int line;              // of synced lyrics, -1 before the first
    uint32_t position_ms;  // of the track, as heard
    uint32_t duration_ms;  // of the track, 0 if unknown
} aka_lyrics_view_t;

// Fills `view`; what it points to stays until aka_lyrics_unlock(). Short work
// only in between, and no other call of this header. Any task.
void aka_lyrics_lock(aka_lyrics_view_t *view);
void aka_lyrics_unlock(void);

// Called about every 30 ms in the lyrics task while set; NULL stops it.
typedef void (*aka_lyrics_watch_fn)(uint32_t now_ms);
void aka_lyrics_watch(aka_lyrics_watch_fn fn);
// A clock that only goes forward, the one the watch is given.
uint32_t aka_lyrics_now_ms(void);
