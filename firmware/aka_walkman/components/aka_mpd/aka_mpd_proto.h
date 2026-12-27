// The words of the MPD protocol: quoting, command lines and reply lines. Plain
// C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_mpd.h"

#define AKA_MPD_DEFAULT_PORT 6600
#define AKA_MPD_HOST_BYTES 64
#define AKA_MPD_COMMAND_BYTES 1200 // a command line with both names quoted

// Writes `verb "arg" ...\n`. Quotes and backslashes in an argument are escaped
// with a backslash. `bare` (NULL allowed) is added after the arguments as it is,
// for words such as `window 0:50`. false: it does not fit, or an argument holds
// a line break, which the protocol cannot carry.
bool aka_mpd_command(char *out, size_t size, const char *verb, const char *const *args,
                     size_t count, const char *bare);

typedef enum {
    AKA_MPD_LINE_PAIR, // "key: value"
    AKA_MPD_LINE_OK,
    AKA_MPD_LINE_ACK,
    AKA_MPD_LINE_OTHER,
} aka_mpd_line_t;

// `line` without its line break. For a pair it is cut in two: `key` and `value`
// point into it.
aka_mpd_line_t aka_mpd_line(char *line, const char **key, const char **value);

// The message of "ACK [error@index] {command} message"; the whole line if it is
// not of that form.
const char *aka_mpd_ack_text(const char *line);

// "OK MPD 0.23.5": the version goes to `version`.
bool aka_mpd_greeting(const char *line, char *version, size_t size);

// "host", "host:port" or "[v6]:port". false: empty, too long, or a bad port.
bool aka_mpd_address(const char *text, char host[AKA_MPD_HOST_BYTES], uint16_t *port);

// Takes one line of `status` or `currentsong` into the structure.
void aka_mpd_status_field(aka_mpd_status_t *status, const char *key, const char *value);
void aka_mpd_song_field(aka_mpd_song_t *song, const char *key, const char *value);

// "12.345" seconds as milliseconds; 0 for what is not a number.
uint32_t aka_mpd_seconds_ms(const char *text);

// Copies at most size - 1 bytes and never cuts a UTF-8 character in two.
void aka_mpd_copy(char *out, size_t size, const char *text);

// What follows the last '/', or all of it.
const char *aka_mpd_basename(const char *uri);
