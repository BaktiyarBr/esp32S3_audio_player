// One play in the queue, and its line in the file (a JSON object). Plain C,
// tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_SCROBBLE_TEXT_BYTES 128 // as aka_tags and aka_session have it
// Longest line with its newline and terminator: three texts, every byte of them
// written as \u00XX, and the numbers.
#define AKA_SCROBBLE_LINE_BYTES 2560

typedef struct {
    char artist[AKA_SCROBBLE_TEXT_BYTES];
    char title[AKA_SCROBBLE_TEXT_BYTES];
    char album[AKA_SCROBBLE_TEXT_BYTES];
    uint32_t duration_s; // 0 if unknown
    int64_t start;       // UTC, seconds; 0: the clock was not set
    uint32_t boot;       // which start of the player recorded it
    uint32_t up_s;       // seconds after that start when the track began
    uint32_t played_s;
    uint8_t done;      // AKA_SCROBBLE_* bits of the services that are through with it
    bool time_unknown; // `start` is a guess: when the clock was set, less played_s
} aka_scrobble_entry_t;

// The line, without its newline. False if `size` is too small.
bool aka_scrobble_entry_write(const aka_scrobble_entry_t *entry, char *line, size_t size);

// False for anything that is not such a line: cut off, damaged, or without an
// artist and a title. A newline at the end is allowed.
bool aka_scrobble_entry_read(const char *line, aka_scrobble_entry_t *entry);

// Adds `text` as a JSON string, quotes included, at `*used` of `out`. False if
// it does not fit; `out` stays terminated.
bool aka_scrobble_json_string(char *out, size_t size, size_t *used, const char *text);
