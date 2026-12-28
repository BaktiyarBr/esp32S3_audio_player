// ID3v2.3 and 2.4. Plain C, tested on the host.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "aka_tags_priv.h"

#define HEADER_BYTES 10
#define FLAG_UNSYNC 0x80
#define FLAG_EXTENDED 0x40
#define FLAG_FOOTER 0x10
// Of a frame's second flag byte.
#define V3_SKIP (0x80 | 0x40) // compressed or encrypted
#define V3_GROUP 0x20
#define V4_GROUP 0x40
#define V4_SKIP (0x08 | 0x04)
#define V4_UNSYNC 0x02
#define V4_LENGTH 0x01
// Enough for 127 bytes of UTF-8 from any encoding.
#define TEXT_FRAME_BYTES 512
#define MIME_MAX 64

typedef struct {
    int version; // 3 or 4
    bool unsync; // the header flag
    aka_region_t tag;
} id3_t;

// The payload of one frame: `left` bytes of another stream.
typedef struct {
    aka_stream_t base;
    aka_stream_t *from;
    size_t left;
} frame_t;

static size_t frame_read(aka_stream_t *stream, void *buffer, size_t len)
{
    frame_t *frame = (frame_t *)stream;
    const size_t want = len < frame->left ? len : frame->left;
    const size_t got = aka_stream_read(frame->from, buffer, want);
    frame->left -= got;
    return got;
}

static uint32_t syncsafe(const uint8_t *p)
{
    return (uint32_t)p[0] << 21 | (uint32_t)p[1] << 14 | (uint32_t)p[2] << 7 | p[3];
}

static bool is_syncsafe(const uint8_t *p)
{
    return ((p[0] | p[1] | p[2] | p[3]) & 0x80) == 0;
}

uint64_t aka_id3v2_size(aka_file_t *file, uint64_t offset)
{
    uint8_t header[HEADER_BYTES];
    if (aka_file_read(file, offset, header, sizeof(header)) != sizeof(header)
        || memcmp(header, "ID3", 3) != 0 || header[3] == 0xff || !is_syncsafe(header + 6)) {
        return 0;
    }
    const bool footer = (header[5] & FLAG_FOOTER) != 0;
    return (uint64_t)HEADER_BYTES + syncsafe(header + 6) + (footer ? HEADER_BYTES : 0);
}

// The bytes of the string at `data` with its terminator.
static size_t string_bytes(uint8_t encoding, const uint8_t *data, size_t len)
{
    const size_t unit = encoding == AKA_TEXT_UTF16 || encoding == AKA_TEXT_UTF16BE ? 2 : 1;
    for (size_t i = 0; i + unit <= len; i += unit) {
        if (data[i] == 0 && (unit == 1 || data[i + 1] == 0)) {
            return i + unit;
        }
    }
    return len;
}

// "(17)", "17", "(17)Hard rock" and plain names.
static void apply_genre(aka_tags_t *tags, const char *text)
{
    const bool bracketed = text[0] == '(';
    char *end = NULL;
    const unsigned long number = strtoul(text + (bracketed ? 1 : 0), &end, 10);
    const bool numeric = end != text + (bracketed ? 1 : 0) && number <= 255
                         && (bracketed ? *end == ')' : *end == '\0')
                         && text[bracketed ? 1 : 0] >= '0' && text[bracketed ? 1 : 0] <= '9';
    if (!numeric) {
        aka_field_text(tags->genre, text);
        return;
    }
    if (bracketed && end[1] != '\0') {
        aka_field_text(tags->genre, end + 1); // the refinement
        return;
    }
    const char *name = aka_id3_genre((unsigned)number);
    if (name != NULL) {
        aka_field_text(tags->genre, name);
    }
}

// The item name of a text frame, or NULL.
static const char *key_of(const char *id)
{
    static const char *const frames[][2] = {
        {"TIT2", "TITLE"},       {"TPE1", "ARTIST"}, {"TALB", "ALBUM"},
        {"TPE2", "ALBUMARTIST"}, {"TRCK", "TRACK"},  {"TPOS", "DISC"},
        {"TYER", "YEAR"},        {"TDRC", "YEAR"},   {"TCON", "GENRE"},
    };
    for (size_t i = 0; i < sizeof(frames) / sizeof(frames[0]); i++) {
        if (memcmp(id, frames[i][0], 4) == 0) {
            return frames[i][1];
        }
    }
    return NULL;
}

static void parse_text(frame_t *frame, const char *key, aka_tags_t *tags)
{
    uint8_t data[TEXT_FRAME_BYTES];
    const size_t len = aka_stream_read(&frame->base, data, sizeof(data));
    if (len < 1) {
        return;
    }
    char text[AKA_TAGS_TEXT_BYTES];
    aka_text_decode((aka_text_encoding_t)data[0], data + 1, len - 1, text);
    if (text[0] == '\0') {
        return;
    }
    if (strcmp(key, "GENRE") == 0) {
        apply_genre(tags, text);
    } else {
        aka_field_apply(tags, key, text);
    }
}

// TXXX: a description and a value; ReplayGain lives here.
static void parse_user_text(frame_t *frame, aka_tags_t *tags)
{
    uint8_t data[TEXT_FRAME_BYTES];
    const size_t len = aka_stream_read(&frame->base, data, sizeof(data));
    if (len < 1) {
        return;
    }
    const size_t name_bytes = string_bytes(data[0], data + 1, len - 1);
    char name[AKA_TAGS_TEXT_BYTES];
    char value[AKA_TAGS_TEXT_BYTES];
    aka_text_decode((aka_text_encoding_t)data[0], data + 1, name_bytes, name);
    aka_text_decode((aka_text_encoding_t)data[0], data + 1 + name_bytes, len - 1 - name_bytes,
                    value);
    if (strncasecmp(name, "replaygain_", strlen("replaygain_")) == 0) {
        aka_field_apply(tags, name, value);
    }
}

// Reads past a terminated string of the frame. False if the frame ends first.
static bool skip_string(frame_t *frame, uint8_t encoding)
{
    const size_t unit = encoding == AKA_TEXT_UTF16 || encoding == AKA_TEXT_UTF16BE ? 2 : 1;
    uint8_t c[2] = {0, 0};
    while (aka_stream_exact(&frame->base, c, unit)) {
        if (c[0] == 0 && (unit == 1 || c[1] == 0)) {
            return true;
        }
    }
    return false;
}

// APIC: encoding, MIME type, picture type, description, picture.
static void parse_picture(frame_t *frame, const aka_region_t *raw, aka_tags_t *tags)
{
    uint8_t encoding = 0;
    char mime[MIME_MAX] = {0};
    size_t used = 0;
    if (!aka_stream_exact(&frame->base, &encoding, 1)) {
        return;
    }
    for (char c = 0; aka_stream_exact(&frame->base, &c, 1) && c != '\0';) {
        if (used < sizeof(mime) - 1) {
            mime[used++] = c;
        }
    }
    uint8_t type = 0;
    if (strcmp(mime, "-->") == 0 // a link, not a picture
        || !aka_stream_exact(&frame->base, &type, 1) || !skip_string(frame, encoding)) {
        return;
    }
    const uint64_t start = raw->pos;
    aka_tags_picture_t picture = {.offset = start, .type = type, .unsync = raw->unsync};
    aka_stream_skip(&frame->base, frame->left);
    picture.length = (uint32_t)(raw->pos - start);
    aka_field_picture(tags, &picture);
}

static void parse_frame(frame_t *frame, const aka_region_t *raw, const char *id, aka_tags_t *tags)
{
    const char *key = key_of(id);
    if (key != NULL) {
        parse_text(frame, key, tags);
    } else if (memcmp(id, "TXXX", 4) == 0) {
        parse_user_text(frame, tags);
    } else if (memcmp(id, "APIC", 4) == 0) {
        parse_picture(frame, raw, tags);
    }
}

static bool valid_id(const uint8_t *id)
{
    for (int i = 0; i < 4; i++) {
        const bool upper = id[i] >= 'A' && id[i] <= 'Z';
        const bool digit = id[i] >= '0' && id[i] <= '9';
        if (!upper && !digit) {
            return false;
        }
    }
    return true;
}

// Takes `size` bytes of payload off the tag and parses them.
static void take_frame(id3_t *id3, const uint8_t *header, uint32_t size, aka_tags_t *tags)
{
    const uint8_t flags = header[9];
    const bool v4 = id3->version == 4;
    const bool skip = (flags & (v4 ? V4_SKIP : V3_SKIP)) != 0;
    size_t extra = 0;
    extra += (flags & (v4 ? V4_GROUP : V3_GROUP)) != 0 ? 1 : 0;
    extra += v4 && (flags & V4_LENGTH) != 0 ? 4 : 0;
    if (skip || extra > size) {
        aka_stream_skip(&id3->tag.base, size);
        return;
    }
    aka_stream_skip(&id3->tag.base, extra);
    const size_t payload = size - extra;
    // 2.4 unsynchronises frame by frame; the size counts the bytes in the file.
    if (v4 && (id3->unsync || (flags & V4_UNSYNC) != 0)) {
        aka_region_t raw;
        aka_region_init(&raw, id3->tag.file, id3->tag.pos, id3->tag.pos + payload, true);
        frame_t frame = {.base = {.read = frame_read}, .from = &raw.base, .left = payload};
        parse_frame(&frame, &raw, (const char *)header, tags);
        aka_stream_skip(&id3->tag.base, payload);
        return;
    }
    frame_t frame = {.base = {.read = frame_read}, .from = &id3->tag.base, .left = payload};
    parse_frame(&frame, &id3->tag, (const char *)header, tags);
    aka_stream_skip(&id3->tag.base, frame.left);
}

static void parse_frames(id3_t *id3, aka_tags_t *tags)
{
    uint8_t header[HEADER_BYTES];
    // Fewer than ten bytes, or a zero, is the padding.
    while (aka_stream_exact(&id3->tag.base, header, sizeof(header)) && header[0] != 0) {
        const bool plain_size = id3->version == 3 || !is_syncsafe(header + 4);
        const uint32_t size = plain_size ? aka_be32(header + 4) : syncsafe(header + 4);
        if (!valid_id(header) || size > id3->tag.end - id3->tag.pos) {
            tags->corrupt = true;
            return;
        }
        take_frame(id3, header, size, tags);
    }
}

static void skip_extended_header(id3_t *id3)
{
    uint8_t size[4];
    if (!aka_stream_exact(&id3->tag.base, size, sizeof(size))) {
        return;
    }
    // 2.3 leaves the size field out of the size, 2.4 counts it.
    const uint32_t rest = id3->version == 3     ? aka_be32(size)
                          : syncsafe(size) >= 4 ? syncsafe(size) - 4
                                                : 0;
    aka_stream_skip(&id3->tag.base, rest);
}

void aka_id3v2_parse(aka_file_t *file, uint64_t offset, aka_tags_t *tags)
{
    uint8_t header[HEADER_BYTES];
    if (aka_id3v2_size(file, offset) == 0
        || aka_file_read(file, offset, header, sizeof(header)) != sizeof(header) || header[3] < 3
        || header[3] > 4) {
        return;
    }
    id3_t id3 = {.version = header[3], .unsync = (header[5] & FLAG_UNSYNC) != 0};
    const uint64_t start = offset + HEADER_BYTES;
    const uint64_t end = start + syncsafe(header + 6);
    if (end > file->size) {
        tags->corrupt = true;
    }
    aka_region_init(&id3.tag, file, start, end, id3.version == 3 && id3.unsync);
    if ((header[5] & FLAG_EXTENDED) != 0) {
        skip_extended_header(&id3);
    }
    parse_frames(&id3, tags);
}
