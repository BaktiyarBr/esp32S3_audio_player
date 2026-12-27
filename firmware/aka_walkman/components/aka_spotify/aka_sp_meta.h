// What the server says about a track or an episode: the names to show, which
// Ogg Vorbis file to ask for and the cover's id. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_SP_GID_BYTES 16
#define AKA_SP_FILE_BYTES 20
#define AKA_SP_NAME_BYTES 128 // of a title, an artist, an album

typedef struct {
    char title[AKA_SP_NAME_BYTES];
    char artist[AKA_SP_NAME_BYTES];
    char album[AKA_SP_NAME_BYTES];
    uint32_t duration_ms;
    uint8_t gid[AKA_SP_GID_BYTES]; // of the track whose file it is
    uint8_t file[AKA_SP_FILE_BYTES];
    uint16_t kbps; // 96, 160 or 320
    bool has_cover;
    uint8_t cover[AKA_SP_FILE_BYTES];
} aka_sp_meta_t;

typedef enum {
    AKA_SP_META_OK,
    AKA_SP_META_UNAVAILABLE, // not in this country, or no Ogg Vorbis file
    AKA_SP_META_DAMAGED,
} aka_sp_meta_result_t;

// `country` is the two letters the server gave, "" if it has not. The best
// quality that is offered is taken.
aka_sp_meta_result_t aka_sp_meta_read(const uint8_t *data, size_t len, bool episode,
                                      const char *country, aka_sp_meta_t *out);
