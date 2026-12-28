// Chapters from the CHAP frames of an ID3v2.3 or 2.4 tag.
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "spk_chapters.h"

#define HEADER_BYTES 10
#define TAG_FLAG_UNSYNC 0x80
#define TAG_FLAG_EXTENDED 0x40
#define FRAME_FLAG_UNSYNC 0x02  // 2.4
#define FRAME_FLAG_LENGTH 0x01  // 2.4: four bytes of length in front
#define FRAME_FLAGS_UNREADABLE 0x0c // 2.4: compressed or encrypted
#define FRAME_V3_UNREADABLE 0xc0
#define CHAP_MAX_BYTES 1024     // a picture in a chapter is cut off
#define CHAP_TIMES_BYTES 16

typedef struct {
    FILE *file;
    long at;      // next byte of the tag in the file
    long end;     // of the tag
    bool unsync;  // of the whole tag, 2.3
    bool was_ff;  // the last byte read was 0xff
    int version;
} tag_t;

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t syncsafe(const uint8_t *p)
{
    return (uint32_t)(p[0] & 0x7f) << 21 | (uint32_t)(p[1] & 0x7f) << 14
           | (uint32_t)(p[2] & 0x7f) << 7 | (p[3] & 0x7f);
}

// Removes the 0x00 behind every 0xff; returns the new length.
static size_t resync(uint8_t *data, size_t n)
{
    size_t made = 0;
    for (size_t i = 0; i < n; i++) {
        data[made++] = data[i];
        if (data[i] == 0xff && i + 1 < n && data[i + 1] == 0x00) {
            i++;
        }
    }
    return made;
}

// `n` bytes of the tag into `out` (NULL: skip them).
static bool take(tag_t *tag, uint8_t *out, size_t n)
{
    // Unsigned: a size from a damaged file may be anything, and `long` has 32 bits.
    if (n > (size_t)(tag->end - tag->at)) {
        return false;
    }
    if (!tag->unsync) {
        if ((out != NULL
             && (fseek(tag->file, tag->at, SEEK_SET) != 0 || fread(out, 1, n, tag->file) != n))) {
            return false;
        }
        tag->at += (long)n;
        return true;
    }
    if (fseek(tag->file, tag->at, SEEK_SET) != 0) {
        return false;
    }
    for (size_t i = 0; i < n;) {
        const int c = tag->at < tag->end ? fgetc(tag->file) : EOF;
        if (c == EOF) {
            return false;
        }
        tag->at++;
        if (tag->was_ff && c == 0x00) {
            tag->was_ff = false;
            continue;
        }
        tag->was_ff = c == 0xff;
        if (out != NULL) {
            out[i] = (uint8_t)c;
        }
        i++;
    }
    return true;
}

// The title of a chapter is in a TIT2 frame inside it.
static void subframes(const uint8_t *data, size_t n, int version, spk_chapter_t *chapter)
{
    size_t at = 0;
    while (at + HEADER_BYTES <= n && data[at] != 0) {
        const uint32_t size = version == 4 ? syncsafe(data + at + 4) : be32(data + at + 4);
        const size_t left = n - at - HEADER_BYTES;
        const size_t used = size < left ? size : left;
        const uint8_t *body = data + at + HEADER_BYTES;
        if (memcmp(data + at, "TIT2", 4) == 0 && used > 1) {
            spk_chapter_title(chapter->title, body + 1, used - 1, body[0]);
            return;
        }
        at += HEADER_BYTES + used;
    }
}

static bool chapter(uint8_t *data, size_t n, int version, spk_chapter_t *out)
{
    const uint8_t *end = memchr(data, '\0', n); // behind the element id
    if (end == NULL || (size_t)(data + n - end) < 1 + CHAP_TIMES_BYTES) {
        return false;
    }
    const uint8_t *times = end + 1;
    *out = (spk_chapter_t){.start_ms = be32(times)};
    subframes(times + CHAP_TIMES_BYTES, (size_t)(data + n - times - CHAP_TIMES_BYTES), version,
              out);
    return true;
}

static bool open_tag(FILE *file, tag_t *tag)
{
    uint8_t head[HEADER_BYTES];
    if (fread(head, 1, sizeof(head), file) != sizeof(head) || memcmp(head, "ID3", 3) != 0
        || (head[3] != 3 && head[3] != 4)) {
        return false;
    }
    *tag = (tag_t){.file = file,
                   .at = HEADER_BYTES,
                   .end = HEADER_BYTES + (long)syncsafe(head + 6),
                   .unsync = head[3] == 3 && (head[5] & TAG_FLAG_UNSYNC) != 0,
                   .version = head[3]};
    if (head[5] & TAG_FLAG_EXTENDED) {
        uint8_t size[4];
        if (!take(tag, size, sizeof(size))) {
            return false;
        }
        // 2.4 counts itself in, 2.3 does not.
        const uint32_t rest = tag->version == 4 ? syncsafe(size) - 4 : be32(size);
        return take(tag, NULL, rest);
    }
    return true;
}

size_t spk_chapters_id3(FILE *file, spk_chapter_t *out, size_t max)
{
    tag_t tag;
    if (!open_tag(file, &tag)) {
        return 0;
    }
    uint8_t *data = malloc(CHAP_MAX_BYTES);
    size_t count = 0;
    uint8_t head[HEADER_BYTES];
    while (data != NULL && count < max && take(&tag, head, sizeof(head)) && head[0] != 0) {
        const uint32_t size = tag.version == 4 ? syncsafe(head + 4) : be32(head + 4);
        const uint8_t flags = head[9];
        const bool unreadable = flags
                                & (tag.version == 4 ? FRAME_FLAGS_UNREADABLE : FRAME_V3_UNREADABLE);
        size_t wanted = 0;
        if (memcmp(head, "CHAP", 4) == 0 && !unreadable) {
            wanted = size < CHAP_MAX_BYTES ? size : CHAP_MAX_BYTES;
        }
        if (wanted > 0 && !take(&tag, data, wanted)) {
            break;
        }
        if (!take(&tag, NULL, size - wanted)) {
            break;
        }
        if (wanted == 0) {
            continue;
        }
        uint8_t *body = data;
        size_t n = wanted;
        if (tag.version == 4 && (flags & FRAME_FLAG_LENGTH) && n >= 4) {
            body += 4;
            n -= 4;
        }
        if (tag.version == 4 && (flags & FRAME_FLAG_UNSYNC)) {
            n = resync(body, n);
        }
        count += chapter(body, n, tag.version, &out[count]);
    }
    free(data);
    return count;
}
