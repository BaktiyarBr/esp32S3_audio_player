// APEv2 at the end of MP3, WavPack and Monkey's Audio files. Plain C, tested on
// the host.
#include <string.h>

#include "aka_tags_priv.h"

#define FOOTER_BYTES 32
#define ID3V1_BYTES 128
#define KEY_BYTES 40
#define VALUE_BYTES 512
#define FLAG_KIND_MASK 0x6 // 0 is text

typedef struct {
    uint64_t start; // of the first item
    uint64_t end;   // of the last one: where the footer begins
    uint32_t count;
} ape_t;

// Looks for a footer that ends at `end`.
static bool find_footer(aka_file_t *file, uint64_t end, ape_t *ape, aka_tags_t *tags)
{
    uint8_t footer[FOOTER_BYTES];
    if (end < FOOTER_BYTES
        || aka_file_read(file, end - FOOTER_BYTES, footer, sizeof(footer)) != sizeof(footer)
        || memcmp(footer, "APETAGEX", 8) != 0) {
        return false;
    }
    const uint32_t size = aka_le32(footer + 12); // items and footer
    if (size < FOOTER_BYTES || size > end) {
        tags->corrupt = true;
        return false;
    }
    *ape = (ape_t){.start = end - size, .end = end - FOOTER_BYTES,
                   .count = aka_le32(footer + 16)};
    return true;
}

// The NUL-terminated key. A longer one than any we know comes out empty.
static bool read_key(aka_stream_t *stream, char key[KEY_BYTES])
{
    size_t used = 0;
    for (;;) {
        char c = 0;
        if (!aka_stream_exact(stream, &c, 1)) {
            return false;
        }
        if (c == '\0') {
            break;
        }
        if (used < KEY_BYTES) {
            key[used] = c;
        }
        used++;
    }
    key[used < KEY_BYTES ? used : 0] = '\0';
    return true;
}

static bool parse_item(aka_stream_t *stream, aka_tags_t *tags)
{
    uint8_t header[8];
    char key[KEY_BYTES];
    if (!aka_stream_exact(stream, header, sizeof(header)) || !read_key(stream, key)) {
        return false;
    }
    const uint32_t size = aka_le32(header);
    if ((aka_le32(header + 4) & FLAG_KIND_MASK) != 0) {
        return aka_stream_skip(stream, size);
    }
    char value[VALUE_BYTES];
    const size_t wanted = size < sizeof(value) - 1 ? size : sizeof(value) - 1;
    if (!aka_stream_exact(stream, value, wanted)) {
        return false;
    }
    value[wanted] = '\0';
    aka_field_apply(tags, key, value);
    return aka_stream_skip(stream, size - wanted);
}

void aka_ape_parse(aka_file_t *file, aka_tags_t *tags)
{
    ape_t ape;
    // At the very end, or before an ID3v1 tag.
    if (!find_footer(file, file->size, &ape, tags)
        && (file->size < ID3V1_BYTES
            || !find_footer(file, file->size - ID3V1_BYTES, &ape, tags))) {
        return;
    }
    aka_region_t items;
    aka_region_init(&items, file, ape.start, ape.end, false);
    for (uint32_t i = 0; i < ape.count; i++) {
        if (!parse_item(&items.base, tags)) {
            tags->corrupt = true;
            return;
        }
    }
}
