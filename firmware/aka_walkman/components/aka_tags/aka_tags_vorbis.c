// Vorbis comments, and the FLAC metadata blocks that carry them and the cover.
// Plain C, tested on the host.
#include <string.h>

#include "aka_tags_priv.h"

#define KEY_BYTES 40
#define VALUE_BYTES 512
#define FLAC_HEADER_BYTES 4
#define FLAC_LAST_BLOCK 0x80
#define FLAC_VORBIS_COMMENT 4
#define FLAC_PICTURE 6
#define PICTURE_LIMIT (8u * 1024 * 1024)

static bool read_length(aka_stream_t *stream, uint32_t *length)
{
    uint8_t bytes[4];
    if (!aka_stream_exact(stream, bytes, sizeof(bytes))) {
        return false;
    }
    *length = aka_le32(bytes);
    return true;
}

// One "KEY=value" of `length` bytes. False if the stream ends inside it.
static bool parse_entry(aka_stream_t *stream, uint32_t length, aka_tags_t *tags)
{
    char key[KEY_BYTES];
    size_t used = 0;
    bool named = false;
    while (length > 0 && used < sizeof(key)) {
        char c = 0;
        if (!aka_stream_exact(stream, &c, 1)) {
            return false;
        }
        length--;
        if (c == '=') {
            named = true;
            break;
        }
        key[used++] = c;
    }
    if (!named) {
        return aka_stream_skip(stream, length); // no key we know is this long
    }
    key[used] = '\0';
    char value[VALUE_BYTES];
    const size_t wanted = length < sizeof(value) - 1 ? length : sizeof(value) - 1;
    if (!aka_stream_exact(stream, value, wanted)) {
        return false;
    }
    value[wanted] = '\0';
    aka_field_apply(tags, key, value);
    return aka_stream_skip(stream, length - wanted);
}

void aka_vorbis_comments_parse(aka_stream_t *stream, aka_tags_t *tags)
{
    uint32_t vendor = 0;
    uint32_t count = 0;
    if (!read_length(stream, &vendor) || !aka_stream_skip(stream, vendor)
        || !read_length(stream, &count)) {
        tags->corrupt = true;
        return;
    }
    for (uint32_t i = 0; i < count; i++) {
        uint32_t length = 0;
        if (!read_length(stream, &length) || !parse_entry(stream, length, tags)) {
            tags->corrupt = true;
            return;
        }
    }
}

// type, MIME type, description, four dimensions, then the picture.
static void parse_picture(aka_region_t *block, aka_tags_t *tags)
{
    uint8_t type[4];
    uint8_t length[4];
    if (!aka_stream_exact(&block->base, type, sizeof(type))
        || !aka_stream_exact(&block->base, length, sizeof(length))
        || !aka_stream_skip(&block->base, aka_be32(length))
        || !aka_stream_exact(&block->base, length, sizeof(length))
        || !aka_stream_skip(&block->base, aka_be32(length))
        || !aka_stream_skip(&block->base, 16)
        || !aka_stream_exact(&block->base, length, sizeof(length))) {
        tags->corrupt = true;
        return;
    }
    const aka_tags_picture_t picture = {.offset = block->pos, .length = aka_be32(length),
                                        .type = type[3]};
    // An oversized one is kept, so that the cover can say "too large".
    if (picture.length > block->end - block->pos && picture.length <= PICTURE_LIMIT) {
        tags->corrupt = true;
        return;
    }
    aka_field_picture(tags, &picture);
}

void aka_flac_parse(aka_file_t *file, uint64_t offset, aka_tags_t *tags)
{
    uint64_t pos = offset + 4; // past "fLaC"
    uint8_t header[FLAC_HEADER_BYTES];
    do {
        if (aka_file_read(file, pos, header, sizeof(header)) != sizeof(header)) {
            tags->corrupt = true;
            return;
        }
        const uint32_t length = aka_be32(header) & 0xffffff;
        const uint8_t type = header[0] & 0x7f;
        pos += sizeof(header);
        if (pos + length > file->size) {
            tags->corrupt = true;
        }
        aka_region_t block;
        aka_region_init(&block, file, pos, pos + length, false);
        if (type == FLAC_VORBIS_COMMENT) {
            aka_vorbis_comments_parse(&block.base, tags);
        } else if (type == FLAC_PICTURE) {
            parse_picture(&block, tags);
        }
        pos += length;
    } while ((header[0] & FLAC_LAST_BLOCK) == 0 && pos < file->size);
}
