// The iTunes metadata atoms of MP4: moov/udta/meta/ilst. Plain C, tested on the
// host.
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "aka_tags_priv.h"

#define ATOM_HEADER_BYTES 8
#define DATA_PREFIX_BYTES 8 // type and locale
#define TYPE_UTF8 1
#define TYPE_UTF16 2
#define VALUE_BYTES 512
#define NAME_BYTES 40
#define FRONT_COVER 3

typedef struct {
    uint8_t type[4];
    uint64_t body;
    uint64_t end;      // cut to the parent's end
    uint64_t declared; // body bytes the header claims
} atom_t;

// The atom at *pos inside [*pos, end), and moves *pos past it.
static bool next_atom(aka_file_t *file, uint64_t *pos, uint64_t end, atom_t *atom,
                      aka_tags_t *tags)
{
    uint8_t header[16];
    if (*pos + ATOM_HEADER_BYTES > end
        || aka_file_read(file, *pos, header, ATOM_HEADER_BYTES) != ATOM_HEADER_BYTES) {
        return false;
    }
    uint64_t size = aka_be32(header);
    uint64_t prefix = ATOM_HEADER_BYTES;
    if (size == 1) { // a 64-bit size follows
        if (end - *pos < sizeof(header)
            || aka_file_read(file, *pos + prefix, header + 8, 8) != 8) {
            tags->corrupt = true;
            return false;
        }
        size = (uint64_t)aka_be32(header + 8) << 32 | aka_be32(header + 12);
        prefix = sizeof(header);
    } else if (size == 0) {
        size = end - *pos;
    }
    if (size < prefix) {
        tags->corrupt = true;
        return false;
    }
    memcpy(atom->type, header + 4, sizeof(atom->type));
    atom->body = *pos + prefix;
    atom->declared = size - prefix;
    if (size > end - *pos) {
        tags->corrupt = true;
        size = end - *pos;
    }
    atom->end = *pos + size;
    *pos = atom->end;
    return true;
}

static bool is(const atom_t *atom, const char *type)
{
    return memcmp(atom->type, type, sizeof(atom->type)) == 0;
}

static bool find_atom(aka_file_t *file, uint64_t pos, uint64_t end, const char *type,
                      atom_t *found, aka_tags_t *tags)
{
    while (next_atom(file, &pos, end, found, tags)) {
        if (is(found, type)) {
            return true;
        }
    }
    return false;
}

static const char *key_of(const atom_t *item)
{
    static const char *const names[][2] = {
        {"\251nam", "TITLE"},       {"\251ART", "ARTIST"}, {"\251alb", "ALBUM"},
        {"aART", "ALBUMARTIST"},    {"\251day", "DATE"},   {"\251gen", "GENRE"},
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (is(item, names[i][0])) {
            return names[i][1];
        }
    }
    return NULL;
}

// The value of a data atom, after its type and locale. Returns the byte count.
static size_t read_value(aka_file_t *file, const atom_t *data, uint8_t *value, size_t size,
                         uint8_t *type)
{
    uint8_t prefix[DATA_PREFIX_BYTES];
    if (data->end - data->body < sizeof(prefix)
        || aka_file_read(file, data->body, prefix, sizeof(prefix)) != sizeof(prefix)) {
        return 0;
    }
    *type = prefix[3];
    const uint64_t left = data->end - data->body - sizeof(prefix);
    const size_t wanted = left < size ? (size_t)left : size;
    return aka_file_read(file, data->body + sizeof(prefix), value, wanted);
}

static void apply_text(const char *key, const uint8_t *value, size_t len, uint8_t type,
                       aka_tags_t *tags)
{
    char text[AKA_TAGS_TEXT_BYTES];
    aka_text_decode(type == TYPE_UTF16 ? AKA_TEXT_UTF16BE : AKA_TEXT_UTF8, value, len, text);
    if (text[0] != '\0') {
        aka_field_apply(tags, key, text);
    }
}

// trkn and disk: two bytes of padding, then number and total.
static void apply_pair(const char *key, const char *total_key, const uint8_t *value,
                       size_t len, aka_tags_t *tags)
{
    char text[8];
    if (len >= 4) {
        snprintf(text, sizeof(text), "%u", (unsigned)(value[2] << 8 | value[3]));
        aka_field_apply(tags, key, text);
    }
    if (len >= 6) {
        snprintf(text, sizeof(text), "%u", (unsigned)(value[4] << 8 | value[5]));
        aka_field_apply(tags, total_key, text);
    }
}

static void apply_picture(const atom_t *data, aka_tags_t *tags)
{
    if (data->declared <= DATA_PREFIX_BYTES || data->declared - DATA_PREFIX_BYTES > UINT32_MAX) {
        return;
    }
    const aka_tags_picture_t picture = {
        .offset = data->body + DATA_PREFIX_BYTES,
        .length = (uint32_t)(data->declared - DATA_PREFIX_BYTES),
        .type = FRONT_COVER,
    };
    aka_field_picture(tags, &picture);
}

// "----": a name atom (version and flags, then the text) and a data atom.
static void parse_freeform(aka_file_t *file, const atom_t *item, aka_tags_t *tags)
{
    atom_t name;
    atom_t data;
    if (!find_atom(file, item->body, item->end, "name", &name, tags)
        || !find_atom(file, item->body, item->end, "data", &data, tags)
        || name.end - name.body <= 4) {
        return;
    }
    char key[NAME_BYTES] = {0};
    const uint64_t length = name.end - name.body - 4;
    if (length >= sizeof(key)
        || aka_file_read(file, name.body + 4, key, (size_t)length) != (size_t)length
        || strncasecmp(key, "replaygain_", strlen("replaygain_")) != 0) {
        return;
    }
    uint8_t value[VALUE_BYTES];
    uint8_t type = 0;
    const size_t len = read_value(file, &data, value, sizeof(value), &type);
    apply_text(key, value, len, type, tags);
}

static void parse_item(aka_file_t *file, const atom_t *item, aka_tags_t *tags)
{
    if (is(item, "----")) {
        parse_freeform(file, item, tags);
        return;
    }
    atom_t data;
    if (!find_atom(file, item->body, item->end, "data", &data, tags)) {
        return;
    }
    if (is(item, "covr")) {
        apply_picture(&data, tags);
        return;
    }
    uint8_t value[VALUE_BYTES];
    uint8_t type = 0;
    const size_t len = read_value(file, &data, value, sizeof(value), &type);
    const char *key = key_of(item);
    if (key != NULL) {
        apply_text(key, value, len, type, tags);
    } else if (is(item, "trkn")) {
        apply_pair("TRACK", "TRACKTOTAL", value, len, tags);
    } else if (is(item, "disk")) {
        apply_pair("DISC", "DISCTOTAL", value, len, tags);
    } else if (is(item, "gnre") && len >= 2 && value[1] > 0) {
        const char *genre = aka_id3_genre((unsigned)value[1] - 1);
        if (genre != NULL) {
            aka_field_text(tags->genre, genre);
        }
    }
}

// meta has four bytes of version and flags before its children, except in
// QuickTime files, where the handler atom comes at once.
static uint64_t meta_children(aka_file_t *file, const atom_t *meta)
{
    uint8_t head[8];
    const bool bare = aka_file_read(file, meta->body, head, sizeof(head)) == sizeof(head)
                      && memcmp(head + 4, "hdlr", 4) == 0;
    return meta->body + (bare ? 0 : 4);
}

void aka_mp4_parse(aka_file_t *file, aka_tags_t *tags)
{
    atom_t moov;
    atom_t udta;
    atom_t meta;
    atom_t ilst;
    atom_t item;
    if (!find_atom(file, 0, file->size, "moov", &moov, tags)) {
        return;
    }
    const bool in_udta = find_atom(file, moov.body, moov.end, "udta", &udta, tags)
                         && find_atom(file, udta.body, udta.end, "meta", &meta, tags);
    if (!in_udta && !find_atom(file, moov.body, moov.end, "meta", &meta, tags)) {
        return;
    }
    if (!find_atom(file, meta_children(file, &meta), meta.end, "ilst", &ilst, tags)) {
        return;
    }
    uint64_t pos = ilst.body;
    while (next_atom(file, &pos, ilst.end, &item, tags)) {
        parse_item(file, &item, tags);
    }
}
