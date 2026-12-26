// Reading an MP4 file: the walk over its top-level boxes to "moov", then one
// sample of the audio track at a time. Plain C, tested on the host.
#include <string.h>

#include "aka_streams.h"

// Long audiobooks have tables of some megabytes.
#define MOOV_BYTES_MAX (12 * 1024 * 1024)
// Above 8 channels of 4096 32-bit ALAC frames.
#define PACKET_BYTES_MAX (256 * 1024)
#define TOP_BOXES_MAX 4096
#define SKIP_BYTES_MAX (1ULL << 62) // keeps offsets from overflowing

typedef struct {
    aka_packets_t base;
    aka_src_t *src;
    uint8_t *moov;
    uint8_t *packet; // the largest sample and the padding
    size_t capacity;
    aka_mp4_track_t track;
    aka_mp4_cursor_t cursor;
} mp4_packets_t;

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static esp_err_t read_exactly(aka_src_t *src, void *buffer, size_t len)
{
    size_t got = 0;
    esp_err_t err = aka_src_read_full(src, buffer, len, &got);
    if (err != ESP_OK) {
        return err;
    }
    return got == len ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

// Size of the body of the box that starts here and its type. A size of 0, "to
// the end of the file", gives SKIP_BYTES_MAX. `head`, if not NULL, holds the
// first 8 bytes, already read.
static esp_err_t read_box_header(aka_src_t *src, const uint8_t *head, uint64_t *body,
                                 char type[4])
{
    uint8_t header[16];
    esp_err_t err = ESP_OK;
    if (head != NULL) {
        memcpy(header, head, AKA_HEAD_BYTES);
    } else {
        err = read_exactly(src, header, AKA_HEAD_BYTES);
    }
    if (err != ESP_OK) {
        return err;
    }
    uint64_t size = be32(header);
    size_t header_len = 8;
    memcpy(type, header + 4, 4);
    if (size == 1) {
        err = read_exactly(src, header + 8, 8);
        if (err != ESP_OK) {
            return err;
        }
        size = (uint64_t)be32(header + 8) << 32 | be32(header + 12);
        header_len = 16;
    } else if (size == 0) {
        *body = SKIP_BYTES_MAX;
        return ESP_OK;
    }
    if (size < header_len || size >= SKIP_BYTES_MAX) {
        return ESP_FAIL;
    }
    *body = size - header_len;
    return ESP_OK;
}

// Loads the body of the "moov" box into new memory. A file that ends without
// one was cut off.
static esp_err_t load_moov(aka_src_t *src, const uint8_t *head, uint8_t **moov,
                           size_t *moov_len)
{
    for (int box = 0; box < TOP_BOXES_MAX; box++) {
        uint64_t body = 0;
        char type[4];
        esp_err_t err = read_box_header(src, box == 0 ? head : NULL, &body, type);
        if (err != ESP_OK) {
            return err;
        }
        if (memcmp(type, "moov", 4) == 0) {
            if (body == 0 || body > MOOV_BYTES_MAX) {
                return ESP_ERR_NOT_SUPPORTED;
            }
            *moov = aka_aac_alloc((size_t)body);
            if (*moov == NULL) {
                return ESP_ERR_NO_MEM;
            }
            *moov_len = (size_t)body;
            return read_exactly(src, *moov, (size_t)body);
        }
        // Skipping the media data would lose it on a source that cannot go back.
        if (memcmp(type, "mdat", 4) == 0 && !src->seekable) {
            return ESP_ERR_NOT_SUPPORTED;
        }
        if (body == SKIP_BYTES_MAX) {
            return ESP_ERR_INVALID_SIZE;
        }
        err = aka_src_seek_to(src, src->tell(src) + body);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_FAIL;
}

static esp_err_t mp4_next(aka_packets_t *packets, uint8_t **data, size_t *len)
{
    mp4_packets_t *mp4 = (mp4_packets_t *)packets;
    *len = 0;
    *data = mp4->packet;
    uint64_t offset = 0;
    uint32_t size = 0;
    esp_err_t err = aka_aac_mp4_cursor_next(&mp4->track, &mp4->cursor, &offset, &size);
    if (err != ESP_OK || size == 0) {
        return err;
    }
    if (size > mp4->capacity || offset >= SKIP_BYTES_MAX) {
        return ESP_FAIL;
    }
    err = aka_src_seek_to(mp4->src, offset);
    if (err != ESP_OK) {
        return err;
    }
    err = read_exactly(mp4->src, mp4->packet, size);
    if (err != ESP_OK) {
        return err;
    }
    memset(mp4->packet + size, 0, AKA_PACKET_PADDING);
    *len = size;
    return ESP_OK;
}

static esp_err_t mp4_seek(aka_packets_t *packets, uint64_t index, uint64_t *got)
{
    mp4_packets_t *mp4 = (mp4_packets_t *)packets;
    if (!mp4->src->seekable) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    esp_err_t err = aka_aac_mp4_cursor_seek(&mp4->track, &mp4->cursor, index);
    *got = mp4->cursor.sample;
    return err;
}

static void mp4_close(aka_packets_t *packets)
{
    mp4_packets_t *mp4 = (mp4_packets_t *)packets;
    heap_caps_free(mp4->packet);
    heap_caps_free(mp4->moov);
    heap_caps_free(mp4);
}

// Room for the largest sample of the track.
static esp_err_t alloc_packet(mp4_packets_t *mp4)
{
    uint32_t largest = mp4->track.sample_size;
    const uint32_t listed = mp4->track.stsz == NULL ? 0 : mp4->track.sample_count;
    for (uint32_t i = 0; i < listed; i++) {
        const uint32_t size = aka_aac_mp4_sample_size(&mp4->track, i);
        largest = size > largest ? size : largest;
    }
    if (largest == 0 || largest > PACKET_BYTES_MAX) {
        return ESP_FAIL;
    }
    mp4->capacity = largest;
    mp4->packet = aka_aac_alloc(largest + AKA_PACKET_PADDING);
    return mp4->packet == NULL ? ESP_ERR_NO_MEM : ESP_OK;
}

static esp_err_t load(mp4_packets_t *mp4, const uint8_t *head)
{
    size_t moov_len = 0;
    esp_err_t err = load_moov(mp4->src, head, &mp4->moov, &moov_len);
    if (err == ESP_OK) {
        err = aka_aac_mp4_parse(mp4->moov, moov_len, &mp4->track);
    }
    if (err == ESP_OK) {
        err = alloc_packet(mp4);
    }
    if (err == ESP_OK) {
        err = aka_aac_mp4_cursor_seek(&mp4->track, &mp4->cursor, 0);
    }
    return err;
}

esp_err_t aka_aac_mp4_packets_open(aka_src_t *src, const uint8_t *head, aka_packets_t **out,
                               aka_mp4_track_t *track)
{
    *out = NULL;
    mp4_packets_t *mp4 = aka_aac_alloc(sizeof(*mp4));
    if (mp4 == NULL) {
        return ESP_ERR_NO_MEM;
    }
    *mp4 = (mp4_packets_t){
        .base = {.next = mp4_next, .seek = mp4_seek, .close = mp4_close},
        .src = src,
    };
    esp_err_t err = load(mp4, head);
    if (err != ESP_OK) {
        mp4_close(&mp4->base);
        return err;
    }
    *out = &mp4->base;
    *track = mp4->track;
    return ESP_OK;
}
