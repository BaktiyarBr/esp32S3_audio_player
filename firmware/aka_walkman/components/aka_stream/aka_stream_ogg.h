// Passes an Ogg stream on page by page, for a decoder that was written for
// files: the pages of each logical stream are numbered without gaps (a live
// stream is joined in the middle), a page that continues a packet whose start
// is missing is dropped, and every link of a chain gets a boundary. Plain C,
// tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_stream_sink.h"

#define AKA_OGG_PAGE_MAX (27 + 255 + 255 * 255)
#define AKA_OGG_STREAMS 4

typedef struct {
    bool used;
    bool passed; // the last page went out
    uint32_t serial;
    uint32_t seen; // the last page number that came in
    uint32_t next; // the number the next page goes out with
} aka_ogg_stream_t;

typedef struct {
    size_t len;      // bytes of the page being collected
    size_t searched; // bytes dropped since the last page
    uint64_t pages;  // handed out
    bool past_start; // a page that does not start a stream has gone out
    aka_ogg_stream_t streams[AKA_OGG_STREAMS];
    uint32_t crc[256];
    uint8_t page[AKA_OGG_PAGE_MAX];
} aka_ogg_t;

void aka_ogg_reset(aka_ogg_t *ogg);
// The connection broke: the next one starts its streams anew.
void aka_ogg_break(aka_ogg_t *ogg);
void aka_ogg_feed(aka_ogg_t *ogg, const uint8_t *data, size_t len, const aka_stream_sink_t *sink);
