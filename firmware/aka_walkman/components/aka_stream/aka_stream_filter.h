// Decides what a stream is and passes it on in the shape its decoder needs:
// MP3 and AAC as whole frames, Ogg as renumbered pages, FLAC and WAV as they
// are. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_stream_frames.h"
#include "aka_stream_ogg.h"

// This much without a frame or a page: it is not audio we play.
#define AKA_FILTER_SEARCH_MAX (64 * 1024)
// The most one call may hand out beyond what it was given.
#define AKA_FILTER_HELD_MAX AKA_OGG_PAGE_MAX
#define AKA_FILTER_SNIFF_BYTES 12

typedef enum {
    AKA_FILTER_SNIFF, // the first bytes decide
    AKA_FILTER_FRAMES,
    AKA_FILTER_OGG,
    AKA_FILTER_PASS, // FLAC or WAV
} aka_filter_mode_t;

typedef struct {
    aka_filter_mode_t mode;
    bool failed; // not audio we play
    bool wav;    // of AKA_FILTER_PASS
    bool checked; // the magic of this AKA_FILTER_PASS stream has been seen
    bool given;   // something has been passed on
    size_t sniffed;
    uint8_t sniff[AKA_FILTER_SNIFF_BYTES];
    aka_frames_t frames;
    aka_ogg_t ogg;
} aka_filter_t;

// `content_type` in lower case, without parameters; NULL or empty if the server
// gave none. false: it says that this is not audio we play.
bool aka_filter_start(aka_filter_t *filter, const char *content_type);
void aka_filter_feed(aka_filter_t *filter, const uint8_t *data, size_t len,
                     const aka_stream_sink_t *sink);
// The stream starts again on a new connection, from no particular place.
void aka_filter_restart(aka_filter_t *filter, const aka_stream_sink_t *sink);

// "mp3", "aac", "ogg", "flac" or "wav"; "" while it is not known.
const char *aka_filter_hint(const aka_filter_t *filter);
// Whether a new decoder can start in the middle of it.
bool aka_filter_resumable(const aka_filter_t *filter);
