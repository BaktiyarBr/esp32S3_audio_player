// Ogg pages put together by hand, for what no encoder would write.
#pragma once

#include <stdint.h>
#include <string.h>

#define OGG_CONTINUED 0x01
#define OGG_BOS 0x02
#define OGG_EOS 0x04
#define OGG_SEGMENTS 255

typedef struct {
    uint8_t *data;
    size_t len;
    uint32_t serial;
    uint32_t sequence;
} ogg_writer_t;

static inline uint32_t ogg_crc(const uint8_t *data, size_t len)
{
    uint32_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)data[i] << 24;
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 0x80000000u) != 0 ? crc << 1 ^ 0x04c11db7u : crc << 1;
        }
    }
    return crc;
}

static inline void put_le(uint8_t *out, uint64_t value, int bytes)
{
    for (int i = 0; i < bytes; i++) {
        out[i] = (uint8_t)(value >> (8 * i));
    }
}

static inline void ogg_page(ogg_writer_t *ogg, uint8_t flags, int64_t granule,
                            const uint8_t *lacing, unsigned segments, const uint8_t *body,
                            size_t body_len)
{
    uint8_t *page = ogg->data + ogg->len;
    memset(page, 0, 27);
    memcpy(page, "OggS", 4);
    page[5] = flags;
    put_le(page + 6, (uint64_t)granule, 8);
    put_le(page + 14, ogg->serial, 4);
    put_le(page + 18, ogg->sequence++, 4);
    page[26] = (uint8_t)segments;
    memcpy(page + 27, lacing, segments);
    memcpy(page + 27 + segments, body, body_len);
    const size_t len = 27 + segments + body_len;
    put_le(page + 22, ogg_crc(page, len), 4);
    ogg->len += len;
}

// A packet on pages of its own.
static inline void ogg_packet_pages(ogg_writer_t *ogg, const uint8_t *data, size_t len,
                                    uint8_t flags, int64_t granule)
{
    size_t segments = len / 255 + 1;
    uint8_t continued = 0;
    while (segments > 0) {
        const unsigned here = segments < OGG_SEGMENTS ? (unsigned)segments : OGG_SEGMENTS;
        uint8_t lacing[OGG_SEGMENTS];
        memset(lacing, 255, here);
        size_t body = (size_t)here * 255;
        if (here == segments) {
            lacing[here - 1] = (uint8_t)(len % 255);
            body = len;
        }
        const bool last = here == segments;
        ogg_page(ogg, (uint8_t)(continued | (flags & (last ? OGG_BOS | OGG_EOS : OGG_BOS))),
                 last ? granule : -1, lacing, here, data, body);
        data += body;
        len -= body;
        segments -= here;
        continued = OGG_CONTINUED;
        flags &= (uint8_t)~OGG_BOS;
    }
}
