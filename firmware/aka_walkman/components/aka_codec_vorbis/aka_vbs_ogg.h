// Ogg pages and the packets of one logical stream in them. Unlike libogg's
// framing this keeps to two buffers of a fixed size, can pass over a packet
// without holding it (comments with cover art are megabytes), and calls a
// damaged or missing page an error instead of carrying on behind it.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_src.h"
#include "esp_err.h"

#define AKA_VBS_OGG_MAGIC "OggS"
#define AKA_VBS_OGG_BOS 0x02

typedef struct {
    aka_src_t *src;
    uint8_t *page;     // header, lacing values and body of the current page
    uint8_t *assembly; // for a packet that spans pages
    bool loaded;       // page holds a page
    uint64_t offset;   // of the current page in the source
    uint8_t flags;
    int64_t granule;
    uint32_t serial;
    uint32_t sequence;
    unsigned segments;
    unsigned segment; // the next lacing value to read
    size_t body;      // offset in page of that segment's data
    bool chosen;      // only pages of `stream` are followed
    uint32_t stream;
    bool counting; // next_sequence says which page comes next
    uint32_t next_sequence;
    size_t wasted; // bytes read at what turned out to be no page, since 0 was put here
} aka_vbs_ogg_t;

typedef struct {
    const uint8_t *data; // valid until the next call; NULL if it was not kept
    size_t len;
    int64_t granule; // of the page, if this is the last packet ending on it; else -1
    bool last;       // ends the stream
    bool end;        // there is no packet: the stream is over
} aka_vbs_ogg_packet_t;

// A position between two packets, to come back to.
typedef struct {
    uint64_t offset; // of a page
    uint32_t sequence;
    unsigned segment; // within that page
} aka_vbs_ogg_mark_t;

typedef struct {
    aka_vbs_ogg_mark_t after; // the start of the page behind the one found
    int64_t granule;
    bool last;
} aka_vbs_ogg_found_t;

esp_err_t aka_vbs_ogg_init(aka_vbs_ogg_t *ogg, aka_src_t *src);
void aka_vbs_ogg_free_buffers(aka_vbs_ogg_t *ogg);

// Reads the page at the source's position. ESP_ERR_NOT_FOUND at the end of the
// stream, ESP_ERR_INVALID_SIZE if it ends within the page, ESP_FAIL if the bytes
// are no page or its checksum is wrong.
esp_err_t aka_vbs_ogg_load(aka_vbs_ogg_t *ogg);

// The next packet of the chosen stream. `keep` false passes over its bytes.
// ESP_ERR_INVALID_SIZE if the source ends before the stream does, ESP_FAIL on a
// damaged or missing page.
esp_err_t aka_vbs_ogg_packet(aka_vbs_ogg_t *ogg, bool keep, aka_vbs_ogg_packet_t *packet);

// Loads the page of the next packet, if the current one has none left.
// ESP_ERR_INVALID_SIZE if the source ends first.
esp_err_t aka_vbs_ogg_fill(aka_vbs_ogg_t *ogg);
bool aka_vbs_ogg_page_is_last(const aka_vbs_ogg_t *ogg);

// The mark of the next packet, which must be on the current page.
aka_vbs_ogg_mark_t aka_vbs_ogg_mark(const aka_vbs_ogg_t *ogg);
esp_err_t aka_vbs_ogg_return(aka_vbs_ogg_t *ogg, const aka_vbs_ogg_mark_t *mark);

// Calls fn for every packet that is left on the current page and ends there.
void aka_vbs_ogg_page_packets(const aka_vbs_ogg_t *ogg,
                              void (*fn)(void *context, const uint8_t *data, size_t len),
                              void *context);

// The first whole page of the chosen stream that has a granule position and
// starts at or behind `from` and before `limit`. Damaged bytes are stepped over.
// ESP_ERR_NOT_FOUND if there is none. Leaves no page loaded.
esp_err_t aka_vbs_ogg_find(aka_vbs_ogg_t *ogg, uint64_t from, uint64_t limit,
                           aka_vbs_ogg_found_t *found);

// How far the pages of the stream have been followed from header to header.
typedef struct {
    uint64_t at;      // the next page
    uint64_t end;     // where the stream is over, once seen; else UINT64_MAX
    int64_t sequence; // of the last page of the stream; -1 before the first
    int64_t granule;  // the last one
} aka_vbs_ogg_walk_t;

// Follows the pages from walk->at until `upto`, reading their headers only. A
// file of chained streams may number them all alike, and then nothing on a page
// says which one it is of: they are told apart by what lies between. Sets
// walk->end at the last page of the stream, or where another one begins.
esp_err_t aka_vbs_ogg_walk(aka_vbs_ogg_t *ogg, aka_vbs_ogg_walk_t *walk, uint64_t upto);
