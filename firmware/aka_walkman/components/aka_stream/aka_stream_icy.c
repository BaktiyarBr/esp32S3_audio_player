// Plain C, tested on the host.
#include <stdbool.h>
#include <string.h>

#include "aka_stream_icy.h"

#define TITLE_KEY "StreamTitle='"

void aka_icy_reset(aka_icy_t *icy, uint32_t metaint)
{
    icy->metaint = metaint;
    icy->audio_left = metaint;
    icy->block_bytes = 0;
    icy->block_got = 0;
}

// The length of the UTF-8 sequence at `text`, or 0 if there is none.
static size_t utf8_bytes(const unsigned char *text, size_t left)
{
    if (text[0] < 0x80) {
        return 1;
    }
    const size_t len = text[0] >= 0xc2 && text[0] <= 0xdf   ? 2
                       : (text[0] & 0xf0) == 0xe0           ? 3
                       : text[0] >= 0xf0 && text[0] <= 0xf4 ? 4
                                                            : 0;
    if (len == 0 || len > left) {
        return 0;
    }
    for (size_t i = 1; i < len; i++) {
        if ((text[i] & 0xc0) != 0x80) {
            return 0;
        }
    }
    return len;
}

static bool is_utf8(const unsigned char *text, size_t len)
{
    for (size_t at = 0; at < len;) {
        const size_t step = utf8_bytes(text + at, len - at);
        if (step == 0) {
            return false;
        }
        at += step;
    }
    return true;
}

// Copies `len` bytes as UTF-8, whole characters only. What is not UTF-8 is
// taken as Latin-1, which many stations send. Control characters become spaces.
static void to_utf8(const unsigned char *text, size_t len, char *out, size_t size)
{
    const bool utf8 = is_utf8(text, len);
    size_t at = 0;
    size_t used = 0;
    while (at < len) {
        const size_t step = utf8 ? utf8_bytes(text + at, len - at) : 1;
        const bool wide = !utf8 && text[at] >= 0x80;
        const size_t need = wide ? 2 : step;
        if (used + need >= size) {
            break;
        }
        if (wide) {
            out[used++] = (char)(0xc0 | (text[at] >> 6));
            out[used++] = (char)(0x80 | (text[at] & 0x3f));
        } else if (text[at] < 0x20 || text[at] == 0x7f) {
            out[used++] = ' ';
        } else {
            memcpy(out + used, text + at, step);
            used += step;
        }
        at += step;
    }
    out[used] = '\0';
}

bool aka_icy_title(const char *block, char *title, size_t size)
{
    const char *start = strstr(block, TITLE_KEY);
    if (start == NULL || size == 0) {
        return false;
    }
    start += strlen(TITLE_KEY);
    // A title may hold quotes: it ends at the one before a ';'.
    const char *end = strstr(start, "';");
    if (end == NULL) {
        end = strrchr(start, '\'');
    }
    if (end == NULL) {
        return false;
    }
    to_utf8((const unsigned char *)start, (size_t)(end - start), title, size);
    return true;
}

static void block_done(aka_icy_t *icy, const aka_icy_sink_t *sink)
{
    icy->block[icy->block_got] = '\0';
    char title[AKA_STREAM_TEXT_MAX];
    if (sink->title != NULL && aka_icy_title(icy->block, title, sizeof(title))) {
        sink->title(sink->ctx, title);
    }
    icy->block_bytes = 0;
    icy->block_got = 0;
    icy->audio_left = icy->metaint;
}

void aka_icy_feed(aka_icy_t *icy, const uint8_t *data, size_t len, const aka_icy_sink_t *sink)
{
    if (icy->metaint == 0) {
        if (len > 0) {
            sink->audio(sink->ctx, data, len);
        }
        return;
    }
    size_t at = 0;
    while (at < len) {
        if (icy->block_bytes > 0) {
            const size_t want = icy->block_bytes - icy->block_got;
            const size_t take = want < len - at ? want : len - at;
            memcpy(icy->block + icy->block_got, data + at, take);
            icy->block_got += take;
            at += take;
            if (icy->block_got == icy->block_bytes) {
                block_done(icy, sink);
            }
        } else if (icy->audio_left > 0) {
            const size_t take = icy->audio_left < len - at ? icy->audio_left : len - at;
            sink->audio(sink->ctx, data + at, take);
            icy->audio_left -= (uint32_t)take;
            at += take;
        } else {
            icy->block_bytes = (size_t)data[at++] * 16;
            if (icy->block_bytes == 0) {
                icy->audio_left = icy->metaint;
            }
        }
    }
}
