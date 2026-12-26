// Parts of the console that only this component and its tests use.
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_console.h"

// Commands, sorted by name.
const aka_console_cmd_t *aka_console_commands(void);

// Runs one line and prints its result line. An empty line prints nothing.
void aka_console_execute(const char *line);

// Prints "ERR <reason>" for a line that is not run.
void aka_console_reject(const char *reason);

// Input bytes to lines.
typedef enum {
    AKA_LINE_IGNORED,  // nothing to show
    AKA_LINE_ADDED,    // the byte joined the line
    AKA_LINE_ERASED,   // the last character was removed
    AKA_LINE_DONE,     // end of a good line
    AKA_LINE_TOO_LONG, // end of a line over AKA_CONSOLE_LINE_MAX bytes
    AKA_LINE_BAD,      // end of a line with bytes that are not text
} aka_line_event_t;

typedef struct {
    char text[AKA_CONSOLE_LINE_MAX + 1]; // always NUL terminated
    size_t length;
    uint8_t utf8_missing;
    bool bad;
    bool too_long;
    bool after_cr;
} aka_line_t;

// Start from a zeroed aka_line_t. After DONE, TOO_LONG or BAD, call reset.
aka_line_event_t aka_console_line_feed(aka_line_t *line, uint8_t byte);
void aka_console_line_reset(aka_line_t *line);

// Log output to whole lines.
#define AKA_LOG_BUFFER_BYTES 512

typedef void (*aka_log_emit_fn)(const char *data, size_t size);

typedef struct {
    char text[AKA_LOG_BUFFER_BYTES];
    size_t used;
    const void *writer; // who wrote the unfinished line
} aka_log_buffer_t;

// Formats into the buffer and emits once the text ends in '\n'. An unfinished
// line of another writer is ended first. Returns the length of the formatted
// text, or a negative value on a format error.
int aka_console_log_append(aka_log_buffer_t *buffer, const void *writer,
                           aka_log_emit_fn emit, const char *format, va_list args)
    __attribute__((format(printf, 4, 0)));

// Writes to the terminal in one piece: log output cannot land inside it.
void aka_console_write(const char *data, size_t size);

// Terminal output (target only). It tracks whether the prompt is on the last
// line, so that log output never starts inside it.
void aka_console_out_init(void);
// Shows the prompt and `typed` if they are not on screen, else only `added`.
void aka_console_out_input(const char *typed, const char *added);
void aka_console_out_end_line(void);

// True once the reboot command has run.
bool aka_console_restart_requested(void);
