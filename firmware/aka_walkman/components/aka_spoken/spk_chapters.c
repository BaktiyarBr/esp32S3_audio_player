// See spk_chapters.h.
#include "spk_chapters.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define REPLACEMENT 0xfffd

static size_t put_utf8(char *out, size_t at, uint32_t c)
{
    char bytes[4];
    size_t n = 1;
    if (c < 0x80) {
        bytes[0] = (char)c;
    } else if (c < 0x800) {
        bytes[0] = (char)(0xc0 | (c >> 6));
        bytes[1] = (char)(0x80 | (c & 0x3f));
        n = 2;
    } else if (c < 0x10000) {
        bytes[0] = (char)(0xe0 | (c >> 12));
        bytes[1] = (char)(0x80 | ((c >> 6) & 0x3f));
        bytes[2] = (char)(0x80 | (c & 0x3f));
        n = 3;
    } else {
        bytes[0] = (char)(0xf0 | (c >> 18));
        bytes[1] = (char)(0x80 | ((c >> 12) & 0x3f));
        bytes[2] = (char)(0x80 | ((c >> 6) & 0x3f));
        bytes[3] = (char)(0x80 | (c & 0x3f));
        n = 4;
    }
    if (at + n >= SPK_CHAPTER_TITLE_BYTES) {
        return SPK_CHAPTER_TITLE_BYTES; // full
    }
    memcpy(out + at, bytes, n);
    return at + n;
}

// The next character of UTF-16 text; `*i` moves on.
static uint32_t utf16(const uint8_t *text, size_t length, size_t *i, int big)
{
    const uint32_t c = big ? (uint32_t)(text[*i] << 8 | text[*i + 1])
                           : (uint32_t)(text[*i + 1] << 8 | text[*i]);
    *i += 2;
    if (c < 0xd800 || c > 0xdfff) {
        return c;
    }
    if (c > 0xdbff || *i + 2 > length) {
        return REPLACEMENT;
    }
    const uint32_t low = big ? (uint32_t)(text[*i] << 8 | text[*i + 1])
                             : (uint32_t)(text[*i + 1] << 8 | text[*i]);
    *i += 2;
    return low >= 0xdc00 && low <= 0xdfff ? 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00)
                                          : REPLACEMENT;
}

void spk_chapter_title(char *out, const uint8_t *text, size_t length, int encoding)
{
    int big = encoding == 2;
    size_t i = 0;
    if (encoding == 1 && length >= 2) {
        big = text[0] == 0xfe;
        i = text[0] == 0xfe || text[0] == 0xff ? 2 : 0;
    }
    size_t at = 0;
    const size_t end = SPK_CHAPTER_TITLE_BYTES - 1;
    while (at < end) {
        uint32_t c = 0;
        if (encoding == 1 || encoding == 2) {
            c = i + 2 <= length ? utf16(text, length, &i, big) : 0;
        } else if (encoding == 0) {
            c = i < length ? text[i++] : 0;
        } else {
            break;
        }
        const size_t next = c != 0 ? put_utf8(out, at, c) : 0;
        if (next == 0 || next >= SPK_CHAPTER_TITLE_BYTES) {
            break;
        }
        at = next;
    }
    if (encoding == 3) {
        at = strnlen((const char *)text, length);
        if (at > end) {
            at = end;
            while (at > 0 && (text[at] & 0xc0) == 0x80) {
                at--; // not inside a character
            }
        }
        memcpy(out, text, at);
    }
    out[at] = '\0';
}

static int by_start(const void *a, const void *b)
{
    const uint32_t x = ((const spk_chapter_t *)a)->start_ms;
    const uint32_t y = ((const spk_chapter_t *)b)->start_ms;
    return (x > y) - (x < y);
}

static int has_extension(const char *path, const char *extension)
{
    const char *dot = strrchr(path, '.');
    return dot != NULL && strcasecmp(dot + 1, extension) == 0;
}

size_t spk_chapters_read(const char *path, spk_chapter_t *out, size_t max)
{
    const int mp4 = has_extension(path, "m4b") || has_extension(path, "m4a")
                    || has_extension(path, "mp4");
    size_t count = 0;
    if (mp4 || has_extension(path, "mp3")) {
        FILE *file = fopen(path, "rb");
        if (file != NULL) {
            count = mp4 ? spk_chapters_mp4(file, out, max) : spk_chapters_id3(file, out, max);
            fclose(file);
        }
    }
    if (count == 0) {
        count = spk_chapters_cue(path, out, max);
    }
    qsort(out, count, sizeof(*out), by_start);
    return count;
}

int spk_chapter_at(const spk_chapter_t *chapters, size_t count, uint32_t position_ms)
{
    int at = -1;
    for (size_t i = 0; i < count && chapters[i].start_ms <= position_ms; i++) {
        at = (int)i;
    }
    return at;
}

int spk_chapter_step(const spk_chapter_t *chapters, size_t count, uint32_t position_ms, int step)
{
    const int at = spk_chapter_at(chapters, count, position_ms);
    if (step > 0) {
        return at + 1 < (int)count ? at + 1 : -1;
    }
    if (at < 0) {
        return -1;
    }
    const uint32_t in = position_ms - chapters[at].start_ms;
    return in > SPK_CHAPTER_RESTART_MS || at == 0 ? at : at - 1;
}
