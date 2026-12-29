// The audio track of an MP4 "moov" box: its codec, edit list and sample
// tables. Works on the box held in memory; plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

typedef enum {
    AKA_MP4_AAC, // config: the AudioSpecificConfig
    AKA_MP4_ALAC // config: the 24-byte magic cookie
} aka_mp4_codec_t;

// Every pointer is into the moov box given to aka_aac_mp4_parse(); the tables are
// still big-endian.
typedef struct {
    aka_mp4_codec_t codec;
    const uint8_t *config;
    size_t config_len;
    uint32_t movie_timescale;
    uint32_t media_timescale;
    bool has_edit;
    uint64_t edit_media_time; // media units skipped at the start
    uint64_t edit_duration;   // movie units that are played
    const uint8_t *stts;      // stts_count runs: sample count, duration
    uint32_t stts_count;
    const uint8_t *stsc;      // stsc_count runs: first chunk, samples per chunk, -
    uint32_t stsc_count;
    const uint8_t *stsz;      // sample_count sizes, or NULL if all are sample_size
    uint32_t sample_size;
    uint32_t sample_count;
    const uint8_t *chunks;    // chunk_count file offsets, 32 or 64 bits
    uint32_t chunk_count;
    bool co64;
} aka_mp4_track_t;

// Where the next sample is.
typedef struct {
    uint32_t sample;   // its index
    uint32_t chunk;    // its chunk, counted from 0
    uint32_t in_chunk; // its index in the chunk
    uint32_t run;      // the stsc run of the chunk
    uint64_t offset;   // of the sample in the file
} aka_mp4_cursor_t;

// `moov` is the body of the box. The first sound track with a codec that is
// known. ESP_ERR_NOT_SUPPORTED if there is none, ESP_FAIL if the box is damaged.
esp_err_t aka_aac_mp4_parse(const uint8_t *moov, size_t len, aka_mp4_track_t *track);

// Puts the cursor on sample `index`, or at the end if there are not that many.
esp_err_t aka_aac_mp4_cursor_seek(const aka_mp4_track_t *track, aka_mp4_cursor_t *cursor,
                                  uint64_t index);

// The place and size of the cursor's sample; *size is 0 at the end. Moves on.
esp_err_t aka_aac_mp4_cursor_next(const aka_mp4_track_t *track, aka_mp4_cursor_t *cursor,
                                  uint64_t *offset, uint32_t *size);

uint32_t aka_aac_mp4_sample_size(const aka_mp4_track_t *track, uint32_t index);

// The duration of all samples, in media units (from stts).
uint64_t aka_aac_mp4_duration(const aka_mp4_track_t *track);
