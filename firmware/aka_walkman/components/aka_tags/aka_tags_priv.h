// Shared inside aka_tags. Plain C, tested on the host.
#pragma once

#include <stddef.h>

#include "aka_tags.h"
#include "aka_tags_io.h"

#define AKA_TAGS_LOG "tags"

// Text encodings, numbered as in ID3v2.
typedef enum {
    AKA_TEXT_LATIN1 = 0,
    AKA_TEXT_UTF16 = 1,   // byte order from the BOM, guessed without one
    AKA_TEXT_UTF16BE = 2,
    AKA_TEXT_UTF8 = 3,
} aka_text_encoding_t;

// The first string in `data` (it ends at a NUL or at len) as UTF-8, cut between
// characters to fit `out`, without control characters or trailing spaces.
void aka_text_decode(aka_text_encoding_t encoding, const uint8_t *data, size_t len,
                     char out[AKA_TAGS_TEXT_BYTES]);

// Sets the field named `key` (a Vorbis comment or APE item name, any case:
// "TITLE", "Album Artist", "REPLAYGAIN_TRACK_GAIN", ...) from a UTF-8 value.
// The first value of a field wins, so parse the preferred tag first. Other keys
// are ignored.
void aka_field_apply(aka_tags_t *tags, const char *key, const char *value);

// The same for one text field: kept if it already has a value.
void aka_field_text(char field[AKA_TAGS_TEXT_BYTES], const char *value);

// Keeps the first picture, or the front cover (type 3) if one comes later.
void aka_field_picture(aka_tags_t *tags, const aka_tags_picture_t *picture);

// The name of an ID3v1 genre number, or NULL.
const char *aka_id3_genre(unsigned number);

// The size of the ID3v2 tag at `offset`, header and footer included; 0 if there
// is none.
uint64_t aka_id3v2_size(aka_file_t *file, uint64_t offset);

// Each parser adds what it finds to *tags and sets tags->corrupt on damage.
void aka_id3v2_parse(aka_file_t *file, uint64_t offset, aka_tags_t *tags);
void aka_id3v1_parse(aka_file_t *file, aka_tags_t *tags);
void aka_ape_parse(aka_file_t *file, aka_tags_t *tags);
void aka_flac_parse(aka_file_t *file, uint64_t offset, aka_tags_t *tags);
void aka_ogg_parse(aka_file_t *file, aka_tags_t *tags);
void aka_mp4_parse(aka_file_t *file, aka_tags_t *tags);

// A Vorbis comment list (vendor string, count, "KEY=value" entries).
void aka_vorbis_comments_parse(aka_stream_t *stream, aka_tags_t *tags);
