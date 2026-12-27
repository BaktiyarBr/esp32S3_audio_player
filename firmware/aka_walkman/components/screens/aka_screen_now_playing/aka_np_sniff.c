// What is inside an MP4, an Ogg or a Matroska, for the format badge: the extension does not
// say, and the decoders do not tell. Plain C, tested on the host.
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "aka_np_priv.h"

#define BOX_HEADER 8u
#define BOX_LARGE_HEADER 16u
#define BOXES_MAX 64 // at one level, so that a broken file cannot keep us busy
#define OGG_HEAD_BYTES 128
#define MKA_SEARCH_BYTES 8192 // the track list comes before the sound
#define MKA_CHUNK_BYTES 256
#define STSD_ENTRY_AT 8u // behind version, flags and the entry count

typedef struct {
    uint64_t from; // of the content
    uint64_t end;
} box_t;

static bool read_at(FILE *file, uint64_t offset, void *out, size_t size)
{
    return offset <= (uint64_t)LONG_MAX && fseek(file, (long)offset, SEEK_SET) == 0
           && fread(out, 1, size, file) == size;
}

static uint32_t be32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8
           | bytes[3];
}

// The box that starts at `at` inside `parent`: its type and content.
static bool read_box(FILE *file, box_t parent, uint64_t at, char type[4], box_t *out)
{
    uint8_t header[BOX_LARGE_HEADER];
    if (parent.end - at < BOX_HEADER || !read_at(file, at, header, BOX_HEADER)) {
        return false;
    }
    uint64_t size = be32(header);
    uint64_t head = BOX_HEADER;
    if (size == 1) {
        if (!read_at(file, at + BOX_HEADER, header + BOX_HEADER, BOX_HEADER)) {
            return false;
        }
        size = (uint64_t)be32(header + 8) << 32 | be32(header + 12);
        head = BOX_LARGE_HEADER;
    } else if (size == 0) {
        size = parent.end - at; // to the end
    }
    if (size < head || size > parent.end - at) {
        return false;
    }
    memcpy(type, header + 4, 4);
    *out = (box_t){.from = at + head, .end = at + size};
    return true;
}

// The first box of this type inside `parent`, from `*at` on; `*at` moves past it.
static bool find_box(FILE *file, box_t parent, uint64_t *at, const char *wanted, box_t *out)
{
    for (int i = 0; i < BOXES_MAX && *at < parent.end; i++) {
        char type[4];
        if (!read_box(file, parent, *at, type, out)) {
            return false;
        }
        *at = out->end;
        if (memcmp(type, wanted, 4) == 0) {
            return true;
        }
    }
    return false;
}

static bool child(FILE *file, box_t parent, const char *wanted, box_t *out)
{
    uint64_t at = parent.from;
    return find_box(file, parent, &at, wanted, out);
}

// The codec of one track, AKA_NP_KIND_UNKNOWN for one that is not audio.
static aka_np_kind_t track_kind(FILE *file, box_t trak)
{
    box_t mdia;
    box_t minf;
    box_t stbl;
    box_t stsd;
    uint8_t entry[BOX_HEADER];
    if (!child(file, trak, "mdia", &mdia) || !child(file, mdia, "minf", &minf)
        || !child(file, minf, "stbl", &stbl) || !child(file, stbl, "stsd", &stsd)
        || !read_at(file, stsd.from + STSD_ENTRY_AT, entry, sizeof(entry))) {
        return AKA_NP_KIND_UNKNOWN;
    }
    if (memcmp(entry + 4, "alac", 4) == 0) {
        return AKA_NP_KIND_ALAC;
    }
    return memcmp(entry + 4, "mp4a", 4) == 0 ? AKA_NP_KIND_AAC : AKA_NP_KIND_UNKNOWN;
}

static aka_np_kind_t mp4_kind(FILE *file)
{
    if (fseek(file, 0, SEEK_END) != 0) {
        return AKA_NP_KIND_UNKNOWN;
    }
    const long size = ftell(file);
    box_t moov;
    if (size <= 0 || !child(file, (box_t){.from = 0, .end = (uint64_t)size}, "moov", &moov)) {
        return AKA_NP_KIND_UNKNOWN;
    }
    uint64_t at = moov.from;
    box_t trak;
    aka_np_kind_t kind = AKA_NP_KIND_UNKNOWN;
    for (int i = 0; i < BOXES_MAX && kind == AKA_NP_KIND_UNKNOWN; i++) {
        if (!find_box(file, moov, &at, "trak", &trak)) {
            break;
        }
        kind = track_kind(file, trak);
    }
    return kind;
}

static bool holds(const uint8_t *bytes, size_t length, const char *mark, size_t mark_length)
{
    for (size_t i = 0; i + mark_length <= length; i++) {
        if (memcmp(bytes + i, mark, mark_length) == 0) {
            return true;
        }
    }
    return false;
}

// The first packet of the first stream names the codec.
static aka_np_kind_t ogg_kind(FILE *file)
{
    uint8_t head[OGG_HEAD_BYTES];
    if (fseek(file, 0, SEEK_SET) != 0) {
        return AKA_NP_KIND_UNKNOWN;
    }
    const size_t length = fread(head, 1, sizeof(head), file);
    if (holds(head, length, "OpusHead", 8)) {
        return AKA_NP_KIND_OPUS;
    }
    if (holds(head, length, "\x01vorbis", 7)) {
        return AKA_NP_KIND_VORBIS;
    }
    return holds(head, length, "\x7f" "FLAC", 5) ? AKA_NP_KIND_FLAC : AKA_NP_KIND_UNKNOWN;
}

// Matroska names the codec of a track in its track list.
static aka_np_kind_t mka_kind(FILE *file)
{
    static const struct {
        const char *id;
        size_t length;
        aka_np_kind_t kind;
    } codecs[] = {{"A_OPUS", 6, AKA_NP_KIND_OPUS},
                  {"A_VORBIS", 8, AKA_NP_KIND_VORBIS},
                  {"A_FLAC", 6, AKA_NP_KIND_FLAC}};
    const size_t overlap = 7; // the longest id less one: it may cross two reads
    uint8_t bytes[MKA_CHUNK_BYTES];
    size_t kept = 0;
    if (fseek(file, 0, SEEK_SET) != 0) {
        return AKA_NP_KIND_UNKNOWN;
    }
    for (size_t done = 0; done < MKA_SEARCH_BYTES;) {
        const size_t got = fread(bytes + kept, 1, sizeof(bytes) - kept, file);
        if (got == 0) {
            break;
        }
        done += got;
        const size_t length = kept + got;
        for (size_t i = 0; i < sizeof(codecs) / sizeof(codecs[0]); i++) {
            if (holds(bytes, length, codecs[i].id, codecs[i].length)) {
                return codecs[i].kind;
            }
        }
        kept = length < overlap ? length : overlap;
        memmove(bytes, bytes + length - kept, kept);
    }
    return AKA_NP_KIND_UNKNOWN;
}

static bool has_extension(const char *path, const char *extension)
{
    const char *dot = strrchr(path, '.');
    return dot != NULL && strcasecmp(dot + 1, extension) == 0;
}

aka_np_kind_t aka_np_sniff(const char *path)
{
    const bool mp4 = has_extension(path, "m4a") || has_extension(path, "mp4")
                     || has_extension(path, "m4b");
    const bool ogg = has_extension(path, "ogg") || has_extension(path, "oga");
    const bool mka = has_extension(path, "mka");
    if (!mp4 && !ogg && !mka) {
        return AKA_NP_KIND_UNKNOWN;
    }
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return AKA_NP_KIND_UNKNOWN;
    }
    const aka_np_kind_t kind = mp4   ? mp4_kind(file)
                               : ogg ? ogg_kind(file)
                                     : mka_kind(file);
    fclose(file);
    return kind;
}
