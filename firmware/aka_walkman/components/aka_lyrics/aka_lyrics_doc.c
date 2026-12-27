// The lyrics of one file: building, sorting, wrapping and looking up. Plain C,
// tested on the host.
#include <stdlib.h>
#include <string.h>

#include "aka_lyrics_priv.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

esp_err_t aka_lyrics_builder_init(aka_lyrics_builder_t *builder, size_t text_bytes)
{
    *builder = (aka_lyrics_builder_t){.capacity = text_bytes};
    builder->doc.lines =
        aka_lyrics_alloc((size_t)AKA_LYRICS_LINES_MAX * sizeof(*builder->doc.lines));
    builder->doc.arena = aka_lyrics_alloc(text_bytes > 0 ? text_bytes : 1);
    if (builder->doc.lines == NULL || builder->doc.arena == NULL) {
        aka_lyrics_builder_discard(builder);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

const char *aka_lyrics_builder_text(aka_lyrics_builder_t *builder,
                                    const aka_lyrics_buffer_t *line)
{
    size_t bytes = line->bytes;
    while (bytes > 0 && line->text[bytes - 1] == ' ') {
        bytes--;
    }
    if (bytes + 1 > builder->capacity - builder->used) {
        return NULL;
    }
    char *text = builder->doc.arena + builder->used;
    memcpy(text, line->text, bytes);
    text[bytes] = '\0';
    builder->used += bytes + 1;
    return text;
}

void aka_lyrics_builder_line(aka_lyrics_builder_t *builder, uint32_t ms, const char *text)
{
    if (text == NULL || builder->doc.count >= AKA_LYRICS_LINES_MAX) {
        return;
    }
    builder->doc.lines[builder->doc.count++] = (aka_lyrics_line_t){.ms = ms, .text = text};
}

// By time; lines of the same time stay in the order they were written, which is
// that of their text in the arena.
static int by_time(const void *a, const void *b)
{
    const aka_lyrics_line_t *first = a;
    const aka_lyrics_line_t *second = b;
    if (first->ms != second->ms) {
        return first->ms < second->ms ? -1 : 1;
    }
    return first->text < second->text ? -1 : first->text > second->text;
}

static bool says_something(const aka_lyrics_t *lyrics)
{
    for (size_t i = 0; i < lyrics->count; i++) {
        if (lyrics->lines[i].text[0] != '\0') {
            return true;
        }
    }
    return false;
}

void aka_lyrics_builder_finish(aka_lyrics_builder_t *builder, aka_lyrics_src_t src,
                               bool synced, aka_lyrics_t *out)
{
    if (builder->doc.count >= AKA_LYRICS_LINES_MAX) {
        ESP_LOGW(AKA_LYRICS_TAG, "too many lines, cut at %d", AKA_LYRICS_LINES_MAX);
    }
    if (!says_something(&builder->doc)) {
        aka_lyrics_builder_discard(builder);
        *out = (aka_lyrics_t){0};
        return;
    }
    if (synced) {
        qsort(builder->doc.lines, builder->doc.count, sizeof(*builder->doc.lines), by_time);
    } else { // blank rows at the end would only delay the scrolling
        while (builder->doc.lines[builder->doc.count - 1].text[0] == '\0') {
            builder->doc.count--;
        }
    }
    *out = builder->doc;
    out->src = src;
    out->synced = synced;
    *builder = (aka_lyrics_builder_t){0};
}

void aka_lyrics_builder_discard(aka_lyrics_builder_t *builder)
{
    aka_lyrics_free(&builder->doc);
    *builder = (aka_lyrics_builder_t){0};
}

void aka_lyrics_free(aka_lyrics_t *lyrics)
{
    heap_caps_free(lyrics->lines);
    heap_caps_free(lyrics->rows);
    heap_caps_free(lyrics->arena);
    *lyrics = (aka_lyrics_t){0};
}

// The row that starts at `text`: as many words as fit, or a word that does not
// fit cut. Returns where the next one starts.
static const char *next_row(const char *text, size_t *bytes)
{
    const char *at = text;
    const char *space = NULL;
    for (int chars = 0; chars < AKA_LYRICS_COLUMNS && *at != '\0'; chars++) {
        if (*at == ' ') {
            space = at;
        }
        do {
            at++;
        } while (((uint8_t)*at & 0xc0) == 0x80);
    }
    if (*at != '\0' && *at != ' ' && space != NULL) {
        at = space;
    }
    size_t length = (size_t)(at - text);
    while (length > 0 && text[length - 1] == ' ') {
        length--;
    }
    *bytes = length;
    while (*at == ' ') {
        at++;
    }
    return at;
}

// The rows of all lines; `rows` NULL only counts them. An empty line is a row.
static size_t wrap_into(const aka_lyrics_t *lyrics, aka_lyrics_row_t *rows)
{
    size_t count = 0;
    for (size_t i = 0; i < lyrics->count; i++) {
        const char *text = lyrics->lines[i].text;
        do {
            size_t bytes = 0;
            const char *next = next_row(text, &bytes);
            if (rows != NULL) {
                rows[count] = (aka_lyrics_row_t){.text = text, .bytes = (uint16_t)bytes};
            }
            count++;
            text = next;
        } while (*text != '\0');
    }
    return count;
}

esp_err_t aka_lyrics_wrap(aka_lyrics_t *lyrics)
{
    const size_t count = wrap_into(lyrics, NULL);
    lyrics->rows = count > 0 ? aka_lyrics_alloc(count * sizeof(*lyrics->rows)) : NULL;
    if (count > 0 && lyrics->rows == NULL) {
        return ESP_ERR_NO_MEM;
    }
    lyrics->row_count = wrap_into(lyrics, lyrics->rows);
    return ESP_OK;
}

int aka_lyrics_line_at(const aka_lyrics_t *lyrics, uint32_t ms)
{
    size_t low = 0;
    size_t high = lyrics->count; // lines before `low` have started
    while (low < high) {
        const size_t middle = low + (high - low) / 2;
        if (lyrics->lines[middle].ms <= ms) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return (int)low - 1;
}

const char *aka_lyrics_src_name(aka_lyrics_src_t src)
{
    switch (src) {
    case AKA_LYRICS_SYLT: return "sylt";
    case AKA_LYRICS_USLT: return "uslt";
    case AKA_LYRICS_LRC: return "lrc";
    default: return "none";
    }
}
