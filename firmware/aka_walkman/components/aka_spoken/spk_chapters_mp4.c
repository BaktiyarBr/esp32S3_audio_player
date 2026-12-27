// Chapters of an MP4/M4B file: the text track that another track names in its
// tref/chap box (QuickTime), else the udta/chpl list (Nero).
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "spk_chapters.h"

#define BOX_HEADER 8
#define TABLE_MAX 65536  // entries of a sample table that are believed
#define BOXES_MAX 10000  // in one parent: against a damaged file
#define TRACKS_MAX 32    // of a movie that are looked at

typedef struct {
    long at;  // of the payload
    long end; // behind it
} box_t;

static bool read_at(FILE *file, long at, void *out, size_t n)
{
    return fseek(file, at, SEEK_SET) == 0 && fread(out, 1, n, file) == n;
}

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint64_t be64(const uint8_t *p)
{
    return (uint64_t)be32(p) << 32 | be32(p + 4);
}

static bool word_at(FILE *file, long at, uint32_t *out)
{
    uint8_t raw[4];
    if (!read_at(file, at, raw, sizeof(raw))) {
        return false;
    }
    *out = be32(raw);
    return true;
}

// The box of `type` that is the `skip`th of its kind (from 0) in `parent`.
static bool child(FILE *file, box_t parent, const char *type, int skip, box_t *out)
{
    long at = parent.at;
    for (int i = 0; i < BOXES_MAX && at <= parent.end - BOX_HEADER; i++) {
        uint8_t head[BOX_HEADER];
        if (!read_at(file, at, head, sizeof(head))) {
            return false;
        }
        uint64_t size = be32(head);
        long payload = at + BOX_HEADER;
        if (size == 1) {
            uint8_t wide[8];
            if (!read_at(file, payload, wide, sizeof(wide))) {
                return false;
            }
            size = be64(wide);
            payload += sizeof(wide);
        } else if (size == 0) {
            size = (uint64_t)(parent.end - at);
        }
        if (size < (uint64_t)(payload - at) || size > (uint64_t)(parent.end - at)) {
            return false;
        }
        if (memcmp(head + 4, type, 4) == 0 && skip-- == 0) {
            *out = (box_t){.at = payload, .end = at + (long)size};
            return true;
        }
        at += (long)size;
    }
    return false;
}

static bool path3(FILE *file, box_t parent, const char *a, const char *b, const char *c,
                  box_t *out)
{
    box_t first, second;
    return child(file, parent, a, 0, &first) && child(file, first, b, 0, &second)
           && child(file, second, c, 0, out);
}

static uint32_t track_id(FILE *file, box_t trak)
{
    box_t tkhd;
    uint8_t version = 0;
    uint32_t id = 0;
    if (!child(file, trak, "tkhd", 0, &tkhd) || !read_at(file, tkhd.at, &version, 1)
        || !word_at(file, tkhd.at + (version == 1 ? 20 : 12), &id)) {
        return 0;
    }
    return id;
}

// The id of the chapter track, 0 if no track names one.
static uint32_t chapter_track(FILE *file, box_t moov)
{
    box_t trak, tref, chap;
    for (int i = 0; i < TRACKS_MAX && child(file, moov, "trak", i, &trak); i++) {
        uint32_t id = 0;
        if (child(file, trak, "tref", 0, &tref) && child(file, tref, "chap", 0, &chap)
            && word_at(file, chap.at, &id)) {
            return id;
        }
    }
    return 0;
}

// ---------------- the sample tables of the chapter track ----------------

typedef struct {
    box_t stts, stsz, stsc, stco;
    bool wide; // co64
    uint32_t timescale;
    uint32_t fixed_size, samples;
    uint32_t times, groups, chunks;
} table_t;

static bool open_table(FILE *file, box_t trak, table_t *t)
{
    box_t mdia, mdhd, stbl;
    uint8_t version = 0;
    if (!child(file, trak, "mdia", 0, &mdia) || !child(file, mdia, "mdhd", 0, &mdhd)
        || !read_at(file, mdhd.at, &version, 1)
        || !word_at(file, mdhd.at + (version == 1 ? 20 : 12), &t->timescale)
        || t->timescale == 0 || !path3(file, mdia, "minf", "stbl", "stts", &t->stts)
        || !path3(file, mdia, "minf", "stbl", "stsz", &t->stsz)
        || !path3(file, mdia, "minf", "stbl", "stsc", &t->stsc)
        || !child(file, mdia, "minf", 0, &stbl) || !child(file, stbl, "stbl", 0, &stbl)) {
        return false;
    }
    t->wide = !child(file, stbl, "stco", 0, &t->stco);
    if (t->wide && !child(file, stbl, "co64", 0, &t->stco)) {
        return false;
    }
    return word_at(file, t->stsz.at + 4, &t->fixed_size) && word_at(file, t->stsz.at + 8, &t->samples)
           && word_at(file, t->stts.at + 4, &t->times) && word_at(file, t->stsc.at + 4, &t->groups)
           && word_at(file, t->stco.at + 4, &t->chunks) && t->times <= TABLE_MAX
           && t->groups <= TABLE_MAX && t->chunks <= TABLE_MAX;
}

static uint32_t sample_size(FILE *file, const table_t *t, uint32_t sample)
{
    uint32_t size = t->fixed_size;
    if (size == 0 && !word_at(file, t->stsz.at + 12 + 4 * (long)sample, &size)) {
        return 0;
    }
    return size;
}

static uint64_t chunk_offset(FILE *file, const table_t *t, uint32_t chunk)
{
    uint8_t raw[8] = {0};
    const size_t width = t->wide ? 8 : 4;
    if (!read_at(file, t->stco.at + 8 + (long)(width * chunk), raw, width)) {
        return 0;
    }
    return t->wide ? be64(raw) : be32(raw);
}

// A text sample: two bytes of length, then UTF-8 or UTF-16 with a mark.
static void sample_title(FILE *file, uint64_t offset, uint32_t size, char *out)
{
    uint8_t raw[2 + 2 * SPK_CHAPTER_TITLE_BYTES];
    const size_t n = size < sizeof(raw) ? size : sizeof(raw);
    out[0] = '\0';
    if (n < 2 || offset > INT32_MAX || !read_at(file, (long)offset, raw, n)) {
        return;
    }
    size_t length = (size_t)(raw[0] << 8 | raw[1]);
    length = length < n - 2 ? length : n - 2;
    const bool wide = length >= 2 && ((raw[2] == 0xfe && raw[3] == 0xff)
                                      || (raw[2] == 0xff && raw[3] == 0xfe));
    spk_chapter_title(out, raw + 2, length, wide ? 1 : 3);
}

// When each sample starts, in ms, into the chapters read so far.
static void sample_times(FILE *file, const table_t *t, spk_chapter_t *out, size_t count)
{
    uint64_t at = 0;
    size_t sample = 0;
    for (uint32_t i = 0; i < t->times && sample < count; i++) {
        uint32_t run = 0, delta = 0;
        if (!word_at(file, t->stts.at + 8 + 8 * (long)i, &run)
            || !word_at(file, t->stts.at + 12 + 8 * (long)i, &delta)) {
            break;
        }
        for (uint32_t k = 0; k < run && sample < count; k++, sample++) {
            const uint64_t ms = at * 1000 / t->timescale;
            out[sample].start_ms = ms < UINT32_MAX ? (uint32_t)ms : UINT32_MAX;
            at += delta;
        }
    }
}

static size_t samples(FILE *file, const table_t *t, spk_chapter_t *out, size_t max)
{
    size_t count = 0;
    uint32_t group = 0, per_chunk = 0, next_first = 1;
    for (uint32_t chunk = 0; chunk < t->chunks && count < max && count < t->samples; chunk++) {
        while (group < t->groups && chunk + 1 >= next_first) {
            if (!word_at(file, t->stsc.at + 8 + 12 * (long)group + 4, &per_chunk)) {
                return count;
            }
            group++;
            next_first = UINT32_MAX;
            if (group < t->groups
                && !word_at(file, t->stsc.at + 8 + 12 * (long)group, &next_first)) {
                return count;
            }
        }
        uint64_t offset = chunk_offset(file, t, chunk);
        for (uint32_t k = 0; k < per_chunk && count < max && count < t->samples; k++) {
            const uint32_t size = sample_size(file, t, (uint32_t)count);
            if (size == 0 || offset == 0) {
                return count;
            }
            sample_title(file, offset, size, out[count].title);
            offset += size;
            count++;
        }
    }
    return count;
}

static size_t text_track(FILE *file, box_t moov, spk_chapter_t *out, size_t max)
{
    const uint32_t wanted = chapter_track(file, moov);
    box_t trak;
    for (int i = 0; i < TRACKS_MAX && wanted != 0 && child(file, moov, "trak", i, &trak);
         i++) {
        table_t table;
        if (track_id(file, trak) == wanted && open_table(file, trak, &table)) {
            const size_t count = samples(file, &table, out, max);
            sample_times(file, &table, out, count);
            return count;
        }
    }
    return 0;
}

// version, flags, then (version 1) four bytes, a count, and for each chapter
// its start in 100 ns, the length of the title and the title.
static size_t nero(FILE *file, box_t moov, spk_chapter_t *out, size_t max)
{
    box_t udta, chpl;
    uint8_t version = 0, listed = 0;
    if (!child(file, moov, "udta", 0, &udta) || !child(file, udta, "chpl", 0, &chpl)
        || !read_at(file, chpl.at, &version, 1)) {
        return 0;
    }
    long at = chpl.at + (version != 0 ? 8 : 4);
    if (!read_at(file, at, &listed, 1)) {
        return 0;
    }
    at++;
    size_t count = 0;
    for (unsigned i = 0; i < listed && count < max; i++) {
        uint8_t head[9];
        uint8_t title[255];
        if (at + (long)sizeof(head) > chpl.end || !read_at(file, at, head, sizeof(head))
            || (head[8] > 0 && !read_at(file, at + (long)sizeof(head), title, head[8]))) {
            break;
        }
        const uint64_t ms = be64(head) / 10000;
        out[count].start_ms = ms < UINT32_MAX ? (uint32_t)ms : UINT32_MAX;
        spk_chapter_title(out[count].title, title, head[8], 3);
        at += (long)sizeof(head) + head[8];
        count++;
    }
    return count;
}

size_t spk_chapters_mp4(FILE *file, spk_chapter_t *out, size_t max)
{
    if (fseek(file, 0, SEEK_END) != 0) {
        return 0;
    }
    const box_t whole = {.at = 0, .end = ftell(file)};
    box_t moov;
    if (whole.end <= 0 || !child(file, whole, "moov", 0, &moov)) {
        return 0;
    }
    const size_t count = text_track(file, moov, out, max);
    return count > 0 ? count : nero(file, moov, out, max);
}
