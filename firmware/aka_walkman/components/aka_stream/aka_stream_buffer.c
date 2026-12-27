// Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_stream_buffer.h"

void aka_buffer_init(aka_buffer_t *buffer, uint8_t *memory, size_t size)
{
    memset(buffer, 0, sizeof(*buffer));
    buffer->data = memory;
    buffer->size = size;
}

void aka_buffer_clear(aka_buffer_t *buffer)
{
    buffer->tail = buffer->head;
    buffer->bound_count = 0;
    buffer->title_count = 0;
}

size_t aka_buffer_used(const aka_buffer_t *buffer)
{
    return (size_t)(buffer->head - buffer->tail);
}

size_t aka_buffer_free(const aka_buffer_t *buffer)
{
    return buffer->size - aka_buffer_used(buffer);
}

size_t aka_buffer_write(aka_buffer_t *buffer, const uint8_t *data, size_t len)
{
    const size_t room = aka_buffer_free(buffer);
    len = len < room ? len : room;
    const size_t at = (size_t)(buffer->head % buffer->size);
    const size_t first = len < buffer->size - at ? len : buffer->size - at;
    memcpy(buffer->data + at, data, first);
    memcpy(buffer->data, data + first, len - first);
    buffer->head += len;
    return len;
}

size_t aka_buffer_read(aka_buffer_t *buffer, uint8_t *out, size_t len)
{
    const uint64_t end = buffer->bound_count > 0 ? buffer->bounds[0] : buffer->head;
    const size_t there = (size_t)(end - buffer->tail);
    len = len < there ? len : there;
    const size_t at = (size_t)(buffer->tail % buffer->size);
    const size_t first = len < buffer->size - at ? len : buffer->size - at;
    memcpy(out, buffer->data + at, first);
    memcpy(out + first, buffer->data, len - first);
    buffer->tail += len;
    return len;
}

void aka_buffer_bound(aka_buffer_t *buffer)
{
    const uint64_t last = buffer->bound_count > 0 ? buffer->bounds[buffer->bound_count - 1] : 0;
    // Before the first byte, or twice in one place, it says nothing.
    if (buffer->head == 0 || (buffer->bound_count > 0 && buffer->head == last)) {
        return;
    }
    if (buffer->bound_count == AKA_BUFFER_BOUNDS) {
        // Links shorter than a buffer's sixteenth: the newest mark moves up.
        buffer->bound_count--;
    }
    buffer->bounds[buffer->bound_count++] = buffer->head;
}

bool aka_buffer_at_bound(const aka_buffer_t *buffer)
{
    return buffer->bound_count > 0 && buffer->bounds[0] == buffer->tail;
}

void aka_buffer_pass_bound(aka_buffer_t *buffer)
{
    if (aka_buffer_at_bound(buffer)) {
        buffer->bound_count--;
        memmove(buffer->bounds, buffer->bounds + 1,
                buffer->bound_count * sizeof(buffer->bounds[0]));
    }
}

static void pop_title(aka_buffer_t *buffer)
{
    snprintf(buffer->title, sizeof(buffer->title), "%s", buffer->titles[0].text);
    buffer->title_count--;
    memmove(buffer->titles, buffer->titles + 1, buffer->title_count * sizeof(buffer->titles[0]));
}

void aka_buffer_title(aka_buffer_t *buffer, const char *text)
{
    const char *latest = buffer->title_count > 0 ? buffer->titles[buffer->title_count - 1].text
                                                 : buffer->title;
    if (strcmp(latest, text) == 0) {
        return;
    }
    // The first one is shown at once: there is nothing else to show.
    if (buffer->title_count == 0 && buffer->title[0] == '\0') {
        snprintf(buffer->title, sizeof(buffer->title), "%s", text);
        return;
    }
    if (buffer->title_count == AKA_BUFFER_TITLES) {
        pop_title(buffer);
    }
    aka_buffer_title_t *next = &buffer->titles[buffer->title_count++];
    next->at = buffer->head;
    snprintf(next->text, sizeof(next->text), "%s", text);
}

const char *aka_buffer_current_title(aka_buffer_t *buffer)
{
    while (buffer->title_count > 0 && buffer->titles[0].at <= buffer->tail) {
        pop_title(buffer);
    }
    return buffer->title;
}
