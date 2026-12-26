#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "tag_files.h"

static void put_syncsafe(blob_t *blob, uint32_t value)
{
    for (int shift = 21; shift >= 0; shift -= 7) {
        put_be(blob, (value >> shift) & 0x7f, 1);
    }
}

void put_frame(blob_t *frames, int version, const char *id, uint8_t flags, const void *body,
               size_t len, uint32_t size)
{
    put(frames, id, 4);
    if (version == 4) {
        put_syncsafe(frames, size != 0 ? size : (uint32_t)len);
    } else {
        put_be(frames, size != 0 ? size : (uint32_t)len, 4);
    }
    put_be(frames, flags, 2);
    put(frames, body, len);
}

void put_text(blob_t *frames, int version, const char *id, uint8_t encoding, const void *text,
              size_t len)
{
    static blob_t body;
    body.len = 0;
    put_be(&body, encoding, 1);
    put(&body, text, len);
    put_frame(frames, version, id, 0, body.data, body.len, 0);
}

void put_string(blob_t *frames, int version, const char *id, const char *text)
{
    put_text(frames, version, id, 0, text, strlen(text));
}

void put_apic(blob_t *frames, int version, uint8_t type, const void *picture, size_t len)
{
    static blob_t body;
    body.len = 0;
    put_be(&body, 0, 1);
    put(&body, "image/jpeg", sizeof("image/jpeg"));
    put_be(&body, type, 1);
    put(&body, "art", sizeof("art"));
    put(&body, picture, len);
    put_frame(frames, version, "APIC", 0, body.data, body.len, 0);
}

void put_id3v2(blob_t *file, int version, uint8_t flags, const blob_t *frames)
{
    put(file, "ID3", 3);
    put_be(file, (uint32_t)version, 1);
    put_be(file, 0, 1);
    put_be(file, flags, 1);
    put_syncsafe(file, (uint32_t)frames->len);
    put(file, frames->data, frames->len);
}

void put_comments(blob_t *out, const char *const *comments, int count)
{
    put_le(out, 4, 4);
    put(out, "test", 4);
    put_le(out, (uint32_t)count, 4);
    for (int i = 0; i < count; i++) {
        put_le(out, (uint32_t)strlen(comments[i]), 4);
        put(out, comments[i], strlen(comments[i]));
    }
}

void put_flac_block(blob_t *file, int type, bool last, uint32_t length)
{
    put_be(file, (uint32_t)(type | (last ? 0x80 : 0)), 1);
    put_be(file, length, 3);
}

void put_flac_picture(blob_t *block, const void *picture, size_t len, uint32_t declared)
{
    static const uint8_t dimensions[16];
    put_be(block, 3, 4); // front cover
    put_be(block, 10, 4);
    put(block, "image/jpeg", 10);
    put_be(block, 0, 4); // no description
    put(block, dimensions, sizeof(dimensions));
    put_be(block, declared, 4);
    put(block, picture, len);
}

void put_ogg_packet(blob_t *file, uint32_t serial, const void *packet, size_t len, int segments)
{
    const uint8_t *data = packet;
    size_t left = len / 255 + 1; // lacing values
    uint8_t continued = 0;
    while (left > 0) {
        const int count = left < (size_t)segments ? (int)left : segments;
        static const uint8_t zero[8];
        put(file, "OggS", 4);
        put_be(file, 0, 1);
        put_be(file, continued, 1);
        put(file, zero, sizeof(zero)); // granule position
        put_le(file, serial, 4);
        put(file, zero, 8); // sequence number and CRC
        put_be(file, (uint32_t)count, 1);
        size_t size = 0;
        for (int i = 0; i < count; i++) {
            const size_t lacing = len - size >= 255 ? 255 : len - size;
            put_be(file, (uint32_t)lacing, 1);
            size += lacing;
        }
        put(file, data, size);
        data += size;
        len -= size;
        left -= (size_t)count;
        continued = 1;
    }
}

void put_atom(blob_t *out, const char *type, const void *body, size_t len)
{
    put_be(out, (uint32_t)(len + 8), 4);
    put(out, type, 4);
    put(out, body, len);
}

void put_item(blob_t *ilst, const char *type, uint32_t data_type, const void *value, size_t len)
{
    static blob_t data;
    static blob_t item;
    data.len = 0;
    item.len = 0;
    put_be(&data, data_type, 4);
    put_be(&data, 0, 4);
    put(&data, value, len);
    put_atom(&item, "data", data.data, data.len);
    put_atom(ilst, type, item.data, item.len);
}

void put_mp4(blob_t *file, const blob_t *ilst)
{
    static blob_t meta;
    static blob_t udta;
    static blob_t moov;
    meta.len = 0;
    udta.len = 0;
    moov.len = 0;
    put_be(&meta, 0, 4); // version and flags
    put_atom(&meta, "ilst", ilst->data, ilst->len);
    put_atom(&udta, "meta", meta.data, meta.len);
    put_atom(&moov, "udta", udta.data, udta.len);
    put_atom(file, "ftyp", "M4A \0\0\0\0", 8);
    put_atom(file, "mdat", "audio", 5);
    put_atom(file, "moov", moov.data, moov.len);
}

void put_ape(blob_t *file, const char *const (*items)[2], int count)
{
    static blob_t body;
    body.len = 0;
    for (int i = 0; i < count; i++) {
        put_le(&body, (uint32_t)strlen(items[i][1]), 4);
        put_le(&body, 0, 4);
        put(&body, items[i][0], strlen(items[i][0]) + 1);
        put(&body, items[i][1], strlen(items[i][1]));
    }
    put(file, body.data, body.len);
    put(file, "APETAGEX", 8);
    put_le(file, 2000, 4);
    put_le(file, (uint32_t)body.len + 32, 4);
    put_le(file, (uint32_t)count, 4);
    put_le(file, 0, 4);
    put_le(file, 0, 4);
    put_le(file, 0, 4);
}

void enter_folder(const char *name)
{
    if ((mkdir(name, 0755) != 0 && errno != EEXIST) || chdir(name) != 0) {
        perror(name);
        exit(1);
    }
}
