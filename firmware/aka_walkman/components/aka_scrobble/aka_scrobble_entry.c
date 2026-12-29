// Writes and reads the queue's lines. The reader takes a flat object of strings
// and whole numbers, which is all that is ever written here.
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_scrobble_entry.h"

#define KEY_BYTES 16
#define NUMBER_BYTES 24
#define FIRST_PRINTABLE 0x20

static bool append(char *out, size_t size, size_t *used, const char *text, size_t length)
{
    if (*used + length >= size) {
        return false;
    }
    memcpy(out + *used, text, length);
    *used += length;
    out[*used] = '\0';
    return true;
}

bool aka_scrobble_json_string(char *out, size_t size, size_t *used, const char *text)
{
    bool fits = append(out, size, used, "\"", 1);
    for (const char *c = text; fits && *c != '\0'; c++) {
        char escaped[8];
        if (*c == '"' || *c == '\\') {
            snprintf(escaped, sizeof(escaped), "\\%c", *c);
        } else if ((unsigned char)*c < FIRST_PRINTABLE) {
            snprintf(escaped, sizeof(escaped), "\\u%04x", (unsigned)(unsigned char)*c);
        } else {
            fits = append(out, size, used, c, 1);
            continue;
        }
        fits = append(out, size, used, escaped, strlen(escaped));
    }
    return fits && append(out, size, used, "\"", 1);
}

static bool put_text(char *line, size_t size, size_t *used, const char *key, const char *text)
{
    return append(line, size, used, key, strlen(key))
           && aka_scrobble_json_string(line, size, used, text);
}

bool aka_scrobble_entry_write(const aka_scrobble_entry_t *entry, char *line, size_t size)
{
    size_t used = 0;
    if (size == 0) {
        return false;
    }
    line[0] = '\0';
    if (!put_text(line, size, &used, "{\"artist\":", entry->artist)
        || !put_text(line, size, &used, ",\"title\":", entry->title)
        || !put_text(line, size, &used, ",\"album\":", entry->album)) {
        return false;
    }
    const int length = snprintf(line + used, size - used,
                                ",\"duration\":%" PRIu32 ",\"start\":%" PRId64 ",\"boot\":%" PRIu32
                                ",\"up\":%" PRIu32 ",\"played\":%" PRIu32 ",\"done\":%u%s}",
                                entry->duration_s, entry->start, entry->boot, entry->up_s,
                                entry->played_s, (unsigned)entry->done,
                                entry->time_unknown ? ",\"time_unknown\":1" : "");
    return length > 0 && (size_t)length < size - used;
}

static const char *skip_spaces(const char *at)
{
    while (*at == ' ' || *at == '\t' || *at == '\r' || *at == '\n') {
        at++;
    }
    return at;
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

// The four digits after "\u" as UTF-8 into `out` (3 bytes at most).
static int decode_u(const char *at, char *out)
{
    unsigned code = 0;
    for (int i = 0; i < 4; i++) {
        const int digit = hex_value(at[i]);
        if (digit < 0) {
            return 0;
        }
        code = code * 16 + (unsigned)digit;
    }
    if (code == 0) {
        return 0;
    }
    if (code < 0x80) {
        out[0] = (char)code;
        return 1;
    }
    if (code < 0x800) {
        out[0] = (char)(0xc0 | (code >> 6));
        out[1] = (char)(0x80 | (code & 0x3f));
        return 2;
    }
    out[0] = (char)(0xe0 | (code >> 12));
    out[1] = (char)(0x80 | ((code >> 6) & 0x3f));
    out[2] = (char)(0x80 | (code & 0x3f));
    return 3;
}

// A string at `at` into `out` (NULL: passed over), cut to `size`. Returns what
// follows it, or NULL.
static const char *read_string(const char *at, char *out, size_t size)
{
    if (*at != '"') {
        return NULL;
    }
    size_t used = 0;
    for (at++; *at != '"'; at++) {
        char bytes[3] = {*at};
        int count = 1;
        if (*at == '\0') {
            return NULL;
        }
        if (*at == '\\') {
            at++;
            if (*at == 'u') {
                count = decode_u(at + 1, bytes);
                if (count == 0) {
                    return NULL;
                }
                at += 4;
            } else if (*at == '"' || *at == '\\' || *at == '/') {
                bytes[0] = *at;
            } else {
                return NULL;
            }
        }
        if (out != NULL && used + (size_t)count < size) {
            memcpy(out + used, bytes, (size_t)count);
            used += (size_t)count;
        }
    }
    if (out != NULL && size > 0) {
        out[used] = '\0';
    }
    return at + 1;
}

static void set_number(aka_scrobble_entry_t *entry, const char *key, long long value)
{
    if (strcmp(key, "duration") == 0) {
        entry->duration_s = (uint32_t)value;
    } else if (strcmp(key, "start") == 0) {
        entry->start = value;
    } else if (strcmp(key, "boot") == 0) {
        entry->boot = (uint32_t)value;
    } else if (strcmp(key, "up") == 0) {
        entry->up_s = (uint32_t)value;
    } else if (strcmp(key, "played") == 0) {
        entry->played_s = (uint32_t)value;
    } else if (strcmp(key, "done") == 0) {
        entry->done = (uint8_t)value;
    } else if (strcmp(key, "time_unknown") == 0) {
        entry->time_unknown = value != 0;
    }
}

static const char *read_value(const char *at, const char *key, aka_scrobble_entry_t *entry)
{
    if (*at == '"') {
        char *text = strcmp(key, "artist") == 0  ? entry->artist
                     : strcmp(key, "title") == 0 ? entry->title
                     : strcmp(key, "album") == 0 ? entry->album
                                                 : NULL;
        return read_string(at, text, AKA_SCROBBLE_TEXT_BYTES);
    }
    char *end = NULL;
    const long long value = strtoll(at, &end, 10);
    if (end == at) {
        return NULL;
    }
    set_number(entry, key, value);
    return end;
}

bool aka_scrobble_entry_read(const char *line, aka_scrobble_entry_t *entry)
{
    *entry = (aka_scrobble_entry_t){0};
    const char *at = skip_spaces(line);
    if (*at != '{') {
        return false;
    }
    at++;
    for (;;) {
        char key[KEY_BYTES] = "";
        at = read_string(skip_spaces(at), key, sizeof(key));
        if (at == NULL) {
            return false;
        }
        at = skip_spaces(at);
        if (*at != ':') {
            return false;
        }
        at = read_value(skip_spaces(at + 1), key, entry);
        if (at == NULL) {
            return false;
        }
        at = skip_spaces(at);
        if (*at == '}') {
            break;
        }
        if (*at != ',') {
            return false;
        }
        at++;
    }
    return *skip_spaces(at + 1) == '\0' && entry->artist[0] != '\0' && entry->title[0] != '\0';
}
