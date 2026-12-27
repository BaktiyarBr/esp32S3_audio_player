// LRC: "[mm:ss.xx]text" lines, several times per line, "[offset:+-ms]", ID tags
// and word times "<mm:ss.xx>", which are left out. A file without any time is
// unsynced text. Plain C, tested on the host.
#include <stdlib.h>
#include <string.h>

#include "aka_lyrics_priv.h"
#include "esp_heap_caps.h"

#define TIMES_PER_LINE_MAX 32
#define MINUTE_DIGITS_MAX 4
#define OFFSET_MAX_MS 3600000L
#define MS_PER_S 1000u
#define S_PER_MIN 60u

typedef struct {
    uint32_t times[TIMES_PER_LINE_MAX];
    size_t count;
    const char *text; // what is left of the line, up to `end`
    const char *end;
    bool id_tag; // the line had one
    long offset_ms;
    bool has_offset;
} line_t;

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

// 1 to `max` digits at *at, before `end`.
static bool number(const char **at, const char *end, int max, uint32_t *value, int *digits)
{
    *value = 0;
    int count = 0;
    while (*at < end && count < max && is_digit(**at)) {
        *value = *value * 10 + (uint32_t)(*(*at)++ - '0');
        count++;
    }
    if (digits != NULL) {
        *digits = count;
    }
    return count > 0;
}

// "mm:ss", "mm:ss.x", ".xx" or ".xxx", and nothing else.
static bool parse_time(const char *at, const char *end, uint32_t *ms)
{
    uint32_t minutes = 0;
    uint32_t seconds = 0;
    uint32_t fraction = 0;
    int digits = 0;
    if (!number(&at, end, MINUTE_DIGITS_MAX, &minutes, NULL) || at >= end || *at++ != ':'
        || !number(&at, end, 2, &seconds, NULL)) {
        return false;
    }
    if (at < end && (*at == '.' || *at == ':')) {
        at++;
        if (!number(&at, end, 3, &fraction, &digits)) {
            return false;
        }
        for (; digits < 3; digits++) {
            fraction *= 10;
        }
    }
    *ms = (minutes * S_PER_MIN + seconds) * MS_PER_S + fraction;
    return at == end;
}

// "[ar:...]" and the like. Other brackets, "[Chorus]", are part of the text.
static bool is_id_tag(const char *at, const char *end)
{
    static const char *const keys[] = {"al:", "ar:", "au:", "by:", "id:", "la:",
                                       "length:", "offset:", "re:", "ti:", "tool:", "ve:"};
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        const size_t len = strlen(keys[i]);
        if ((size_t)(end - at) >= len && strncmp(at, keys[i], len) == 0) {
            return true;
        }
    }
    return false;
}

static void take_offset(const char *at, const char *end, line_t *line)
{
    static const char key[] = "offset:";
    if ((size_t)(end - at) <= strlen(key) || strncmp(at, key, strlen(key)) != 0) {
        return;
    }
    char *after = NULL;
    const long value = strtol(at + strlen(key), &after, 10); // stops at ']'
    if (after != at + strlen(key) && after <= end) {
        line->offset_ms = value > OFFSET_MAX_MS    ? OFFSET_MAX_MS
                          : value < -OFFSET_MAX_MS ? -OFFSET_MAX_MS
                                                   : value;
        line->has_offset = true;
    }
}

// The tags at the start of the line [at, end).
static line_t split(const char *at, const char *end)
{
    line_t line = {.end = end};
    for (;;) {
        while (at < end && *at == ' ') {
            at++;
        }
        const char *close = at < end && *at == '[' ? memchr(at, ']', (size_t)(end - at)) : NULL;
        if (close == NULL) {
            break;
        }
        uint32_t ms = 0;
        if (parse_time(at + 1, close, &ms)) {
            if (line.count < TIMES_PER_LINE_MAX) {
                line.times[line.count++] = ms;
            }
        } else if (line.count == 0 && is_id_tag(at + 1, close)) {
            take_offset(at + 1, close, &line);
            line.id_tag = true;
        } else {
            break;
        }
        at = close + 1;
    }
    line.text = at;
    return line;
}

// The text without its word times.
static void strip_words(const char *at, const char *end, aka_lyrics_buffer_t *out)
{
    aka_lyrics_buffer_clear(out);
    // Once the line is full the rest, however long, is of no interest.
    while (at < end && out->chars < AKA_LYRICS_LINE_CHARS) {
        const char *open = memchr(at, '<', (size_t)(end - at));
        const char *stop = open != NULL ? open : end;
        aka_lyrics_buffer_add(out, at, (size_t)(stop - at));
        if (open == NULL) {
            return;
        }
        const char *close = memchr(open, '>', (size_t)(end - open));
        uint32_t ms = 0;
        if (close != NULL && parse_time(open + 1, close, &ms)) {
            at = close + 1;
        } else {
            aka_lyrics_buffer_add(out, open, 1);
            at = open + 1;
        }
    }
}

// Past the line at `at`; *end is set to where it ends.
static const char *next_line(const char *at, const char **end)
{
    const size_t length = strcspn(at, "\r\n");
    *end = at + length;
    const char *next = at + length;
    if (*next == '\r') {
        next++;
    }
    return *next == '\n' ? next + 1 : next;
}

// The timed lines of `text`; the offset, which may stand anywhere, is applied
// to all of them.
static void add_synced(const char *text, aka_lyrics_builder_t *builder)
{
    aka_lyrics_buffer_t words;
    long offset_ms = 0;
    for (const char *at = text, *end = NULL; *at != '\0';) {
        const char *next = next_line(at, &end);
        const line_t line = split(at, end);
        offset_ms = line.has_offset ? line.offset_ms : offset_ms;
        if (line.count > 0) {
            strip_words(line.text, line.end, &words);
            const char *kept = aka_lyrics_builder_text(builder, &words);
            for (size_t i = 0; i < line.count; i++) {
                aka_lyrics_builder_line(builder, line.times[i], kept);
            }
        }
        at = next;
    }
    // A positive offset shows the lyrics sooner.
    for (size_t i = 0; i < builder->doc.count; i++) {
        const int64_t ms = (int64_t)builder->doc.lines[i].ms - offset_ms;
        builder->doc.lines[i].ms = ms > 0 ? (uint32_t)ms : 0;
    }
}

// The lines of a file that has no times.
static void add_unsynced(const char *text, aka_lyrics_builder_t *builder)
{
    aka_lyrics_buffer_t words;
    for (const char *at = text, *end = NULL; *at != '\0';) {
        const char *next = next_line(at, &end);
        const line_t line = split(at, end);
        strip_words(line.text, line.end, &words);
        const bool only_tags = line.id_tag && words.bytes == 0;
        const bool leading_blank = builder->doc.count == 0 && words.bytes == 0;
        if (!only_tags && !leading_blank) {
            aka_lyrics_builder_line(builder, 0, aka_lyrics_builder_text(builder, &words));
        }
        at = next;
    }
}

static esp_err_t parse_text(const char *text, size_t len, aka_lyrics_t *out)
{
    aka_lyrics_builder_t builder;
    // Each kept line is a part of its own line of `text`.
    const size_t room = len + AKA_LYRICS_LINES_MAX + 1;
    esp_err_t err = aka_lyrics_builder_init(&builder, room);
    if (err != ESP_OK) {
        return err;
    }
    add_synced(text, &builder);
    const bool synced = builder.doc.count > 0;
    if (!synced) {
        add_unsynced(text, &builder);
    }
    aka_lyrics_builder_finish(&builder, AKA_LYRICS_LRC, synced, out);
    return ESP_OK;
}

esp_err_t aka_lyrics_parse_lrc(const uint8_t *data, size_t len, aka_lyrics_t *out)
{
    if (out == NULL || (data == NULL && len > 0)) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = (aka_lyrics_t){0};
    if (len == 0) {
        return ESP_OK;
    }
    char *text = aka_lyrics_alloc(2 * len + 1);
    if (text == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const bool utf16 = len >= 2 && ((data[0] == 0xff && data[1] == 0xfe)
                                    || (data[0] == 0xfe && data[1] == 0xff));
    bool big_endian = false;
    const size_t used = aka_lyrics_decode(utf16 ? AKA_LYRICS_UTF16 : AKA_LYRICS_UTF8, data, len,
                                          &big_endian, text);
    const esp_err_t err = parse_text(text, used, out);
    heap_caps_free(text);
    return err;
}
