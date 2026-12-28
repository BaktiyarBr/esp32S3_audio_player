// Collects log output into whole lines. Some libraries print one line in several
// calls. Plain C, tested on the host.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE // vasprintf on the host; ESP-IDF already sets it
#endif

#include <stdio.h>
#include <stdlib.h>

#include "aka_console_priv.h"

static void emit_buffered(aka_log_buffer_t *buffer, aka_log_emit_fn emit)
{
    if (buffer->used > 0) {
        emit(buffer->text, buffer->used);
        buffer->used = 0;
    }
}

// Ends an unfinished line, so that the next writer starts on its own.
static void end_line(aka_log_buffer_t *buffer, aka_log_emit_fn emit)
{
    if (buffer->used > 0) {
        // Always room: a buffered piece leaves at least the terminator's byte.
        buffer->text[buffer->used++] = '\n';
        emit_buffered(buffer, emit);
    }
}

// Returns false, with the buffer unchanged, if the text does not fit.
static __attribute__((format(printf, 3, 0))) bool
append_if_fits(aka_log_buffer_t *buffer, int *length, const char *format, va_list args)
{
    va_list copy;
    va_copy(copy, args);
    size_t room = sizeof(buffer->text) - buffer->used;
    *length = vsnprintf(buffer->text + buffer->used, room, format, copy);
    va_end(copy);
    if (*length < 0 || (size_t)*length >= room) {
        return false;
    }
    buffer->used += (size_t)*length;
    return true;
}

// Text longer than the whole buffer goes out on its own.
static __attribute__((format(printf, 2, 0))) void emit_long(aka_log_emit_fn emit,
                                                            const char *format, va_list args)
{
    char *text = NULL;
    va_list copy;
    va_copy(copy, args);
    int length = vasprintf(&text, format, copy);
    va_end(copy);
    if (length < 0) {
        static const char lost[] = "console: log line lost, no memory\n";
        emit(lost, sizeof(lost) - 1);
        return;
    }
    emit(text, (size_t)length);
    free(text);
}

int aka_console_log_append(aka_log_buffer_t *buffer, const void *writer, aka_log_emit_fn emit,
                           const char *format, va_list args)
{
    if (buffer->writer != writer) {
        end_line(buffer, emit);
        buffer->writer = writer;
    }
    int length = 0;
    if (!append_if_fits(buffer, &length, format, args)) {
        if (length < 0) {
            return length;
        }
        emit_buffered(buffer, emit);
        if (!append_if_fits(buffer, &length, format, args)) {
            emit_long(emit, format, args);
            return length;
        }
    }
    if (buffer->used > 0 && buffer->text[buffer->used - 1] == '\n') {
        emit_buffered(buffer, emit);
    }
    return length;
}
