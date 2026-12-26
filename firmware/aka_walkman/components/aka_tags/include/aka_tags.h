// Metadata and cover art of an audio file. A component that uses it lists
// aka_tags in its PRIV_REQUIRES.
//
// Read: ID3v1 and ID3v2.3/2.4 (also in front of FLAC and WAV), Vorbis comments
// (FLAC, Ogg Vorbis, Opus), APEv2 and MP4 atoms. All text is UTF-8.
//
// Both functions read the card and may take a while; do not call them from the
// audio feed task or while drawing. They keep no state between calls.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

// A text field holds up to 127 bytes, cut between characters, and the NUL.
#define AKA_TAGS_TEXT_BYTES 128

#define AKA_TAGS_COVER_SIDE 32
// Rows of 4 bytes, the leftmost pixel in the highest bit; a set bit is a dark
// pixel. Draw it with aka_lcd_bitmap(x, y, 32, 32, cover.bits).
#define AKA_TAGS_COVER_BYTES (AKA_TAGS_COVER_SIDE * AKA_TAGS_COVER_SIDE / 8)

// Where the picture embedded in a file is. Filled by aka_tags_read().
typedef struct {
    uint64_t offset;
    uint32_t length; // bytes in the file; 0: no embedded picture
    uint8_t type;    // ID3/FLAC picture type, 3 is the front cover
    bool unsync;     // stored with ID3 unsynchronisation
} aka_tags_picture_t;

typedef struct {
    float gain_db;
    float peak;
    bool has_gain;
    bool has_peak;
} aka_tags_gain_t;

// Missing text is "", a missing number is 0.
typedef struct {
    char title[AKA_TAGS_TEXT_BYTES];
    char artist[AKA_TAGS_TEXT_BYTES];
    char album[AKA_TAGS_TEXT_BYTES];
    char album_artist[AKA_TAGS_TEXT_BYTES];
    char genre[AKA_TAGS_TEXT_BYTES];
    uint16_t track;
    uint16_t track_total;
    uint16_t disc;
    uint16_t disc_total;
    uint16_t year;
    aka_tags_gain_t track_gain; // ReplayGain
    aka_tags_gain_t album_gain;
    uint32_t duration_ms; // from the decoder; 0 if no decoder knows it
    aka_tags_picture_t picture;
    bool corrupt; // a tag block is damaged; the fields hold what could be read
} aka_tags_t;

typedef enum {
    AKA_TAGS_COVER_NONE,
    AKA_TAGS_COVER_EMBEDDED,
    AKA_TAGS_COVER_FOLDER, // cover, folder or front .jpg or .png beside the file
} aka_tags_cover_source_t;

typedef struct {
    aka_tags_cover_source_t source;
    // A picture was passed over: over 8 MB, too many pixels or too little PSRAM.
    bool too_large;
    uint32_t crc32; // of bits
    uint8_t bits[AKA_TAGS_COVER_BYTES];
} aka_tags_cover_t;

// ESP_OK also for a file without tags or with damaged ones (see `corrupt`).
// ESP_ERR_NOT_FOUND: no such file. ESP_ERR_NO_MEM. ESP_FAIL: read error, or
// `path` is not a file. On an error *out is all zero.
esp_err_t aka_tags_read(const char *path, aka_tags_t *out);

// The cover of the file at `path`, whose tags are `tags`: the embedded picture,
// else one in its folder. ESP_OK with source NONE if there is no usable one.
// ESP_ERR_NO_MEM, ESP_ERR_INVALID_ARG.
esp_err_t aka_tags_cover(const char *path, const aka_tags_t *tags, aka_tags_cover_t *out);
