// Plain C, tested on the host.
#include <string.h>

#include "aka_stream_ogg.h"

#define HEADER_BYTES 27
#define AT_FLAGS 5
#define AT_SERIAL 14
#define AT_SEQUENCE 18
#define AT_CRC 22
#define AT_SEGMENTS 26
#define CONTINUED 0x01
#define BOS 0x02
#define CRC_POLYNOMIAL 0x04c11db7u

static uint32_t get_le32(const uint8_t *at)
{
    return at[0] | (uint32_t)at[1] << 8 | (uint32_t)at[2] << 16 | (uint32_t)at[3] << 24;
}

static void put_le32(uint8_t *at, uint32_t value)
{
    for (int i = 0; i < 4; i++) {
        at[i] = (uint8_t)(value >> (8 * i));
    }
}

static uint32_t checksum(const aka_ogg_t *ogg, const uint8_t *data, size_t len)
{
    uint32_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc = (crc << 8) ^ ogg->crc[((crc >> 24) ^ data[i]) & 0xff];
    }
    return crc;
}

void aka_ogg_reset(aka_ogg_t *ogg)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t value = i << 24;
        for (int bit = 0; bit < 8; bit++) {
            value = (value << 1) ^ ((value & 0x80000000u) ? CRC_POLYNOMIAL : 0);
        }
        ogg->crc[i] = value;
    }
    ogg->past_start = false;
    ogg->pages = 0;
    aka_ogg_break(ogg);
}

void aka_ogg_break(aka_ogg_t *ogg)
{
    ogg->len = 0;
    ogg->searched = 0;
    memset(ogg->streams, 0, sizeof(ogg->streams));
}

static aka_ogg_stream_t *stream_of(aka_ogg_t *ogg, uint32_t serial, uint32_t sequence)
{
    aka_ogg_stream_t *unused = &ogg->streams[0];
    for (int i = 0; i < AKA_OGG_STREAMS; i++) {
        aka_ogg_stream_t *stream = &ogg->streams[i];
        if (stream->used && stream->serial == serial) {
            return stream;
        }
        unused = stream->used ? unused : stream;
    }
    *unused = (aka_ogg_stream_t){
        .used = true, .serial = serial, .seen = sequence - 1, .next = sequence == 0 ? 0 : 1};
    return unused;
}

// A whole page whose checksum is right.
static void take_page(aka_ogg_t *ogg, size_t bytes, const aka_stream_sink_t *sink)
{
    uint8_t *page = ogg->page;
    const uint8_t flags = page[AT_FLAGS];
    if ((flags & BOS) != 0 && ogg->past_start) {
        sink->boundary(sink->ctx);
        memset(ogg->streams, 0, sizeof(ogg->streams));
        ogg->past_start = false;
    }
    const uint32_t sequence = get_le32(page + AT_SEQUENCE);
    aka_ogg_stream_t *stream = stream_of(ogg, get_le32(page + AT_SERIAL), sequence);
    const bool follows = stream->passed && sequence == stream->seen + 1;
    stream->seen = sequence;
    stream->passed = (flags & CONTINUED) == 0 || follows;
    if (!stream->passed) {
        return;
    }
    put_le32(page + AT_SEQUENCE, stream->next++);
    put_le32(page + AT_CRC, 0);
    put_le32(page + AT_CRC, checksum(ogg, page, bytes));
    ogg->past_start = ogg->past_start || (flags & BOS) == 0;
    ogg->pages++;
    ogg->searched = 0;
    sink->data(sink->ctx, page, bytes);
}

// The length of the page at the start of what is held; 0 while that is not
// known.
static size_t page_bytes(const aka_ogg_t *ogg)
{
    if (ogg->len < HEADER_BYTES) {
        return 0;
    }
    const size_t segments = ogg->page[AT_SEGMENTS];
    if (ogg->len < HEADER_BYTES + segments) {
        return 0;
    }
    size_t bytes = HEADER_BYTES + segments;
    for (size_t i = 0; i < segments; i++) {
        bytes += ogg->page[HEADER_BYTES + i];
    }
    return bytes;
}

static void drop(aka_ogg_t *ogg, size_t bytes)
{
    ogg->len -= bytes;
    memmove(ogg->page, ogg->page + bytes, ogg->len);
}

// Drops up to where the next page may start.
static void resync(aka_ogg_t *ogg)
{
    const uint8_t *next = ogg->len > 1 ? memchr(ogg->page + 1, 'O', ogg->len - 1) : NULL;
    const size_t bytes = next != NULL ? (size_t)(next - ogg->page) : ogg->len;
    ogg->searched += bytes;
    drop(ogg, bytes);
}

static bool intact(aka_ogg_t *ogg, size_t bytes)
{
    const uint32_t stated = get_le32(ogg->page + AT_CRC);
    put_le32(ogg->page + AT_CRC, 0);
    const bool right = checksum(ogg, ogg->page, bytes) == stated;
    put_le32(ogg->page + AT_CRC, stated);
    return right;
}

static void process(aka_ogg_t *ogg, const aka_stream_sink_t *sink)
{
    while (ogg->len >= 4) {
        if (memcmp(ogg->page, "OggS", 4) != 0) {
            resync(ogg);
            continue;
        }
        const size_t bytes = page_bytes(ogg);
        if (bytes == 0 || ogg->len < bytes) {
            return;
        }
        if (!intact(ogg, bytes)) {
            resync(ogg);
            continue;
        }
        take_page(ogg, bytes, sink);
        drop(ogg, bytes);
    }
}

void aka_ogg_feed(aka_ogg_t *ogg, const uint8_t *data, size_t len, const aka_stream_sink_t *sink)
{
    while (len > 0) {
        // Small pieces, so that dropping a page does not move much.
        const size_t room = sizeof(ogg->page) - ogg->len;
        size_t take = len < room ? len : room;
        take = take < 1024 ? take : 1024;
        memcpy(ogg->page + ogg->len, data, take);
        ogg->len += take;
        data += take;
        len -= take;
        process(ogg, sink);
        if (ogg->len == sizeof(ogg->page)) {
            resync(ogg); // cannot happen: every page fits
        }
    }
}
