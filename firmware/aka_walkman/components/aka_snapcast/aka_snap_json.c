#include <string.h>

#include "aka_snap_json.h"

// A server nests five or six deep; what goes further is not followed.
#define DEPTH_MAX 32
#define NUMBER_MAX 1000000000L

static const char *space(const char *at, const char *end)
{
    while (at < end && (*at == ' ' || *at == '\t' || *at == '\r' || *at == '\n')) {
        at++;
    }
    return at;
}

// Behind the closing quote, or NULL. `at` is on the opening one.
static const char *skip_string(const char *at, const char *end)
{
    for (at++; at < end; at++) {
        if (*at == '\\') {
            at++;
        } else if (*at == '"') {
            return at + 1;
        }
    }
    return NULL;
}

static bool delimiter(char c)
{
    return c == ',' || c == '}' || c == ']' || c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// Behind the value that starts at `at`, or NULL. Counts brackets instead of
// recursing, so that no input can run the stack out.
static const char *skip_value(const char *at, const char *end)
{
    int depth = 0;
    at = space(at, end);
    while (at < end) {
        if (*at == '"') {
            at = skip_string(at, end);
            if (at == NULL || depth == 0) {
                return at;
            }
            continue;
        }
        if (*at == '{' || *at == '[') {
            if (++depth > DEPTH_MAX) {
                return NULL;
            }
        } else if (*at == '}' || *at == ']') {
            if (depth == 0) {
                return NULL;
            }
            if (--depth == 0) {
                return at + 1;
            }
        } else if (depth == 0) { // a number, true, false or null
            while (at < end && !delimiter(*at)) {
                at++;
            }
            return at;
        }
        at++;
    }
    return NULL;
}

bool aka_json_member(aka_json_t object, const char *key, aka_json_t *value)
{
    if (object.at == NULL) {
        return false;
    }
    const char *end = object.end;
    const char *at = space(object.at, end);
    if (at >= end || *at != '{') {
        return false;
    }
    const size_t key_len = strlen(key);
    for (at++;;) {
        at = space(at, end);
        if (at >= end || *at != '"') {
            return false;
        }
        const char *name = at + 1;
        const char *name_end = skip_string(at, end);
        if (name_end == NULL) {
            return false;
        }
        at = space(name_end, end);
        if (at >= end || *at != ':') {
            return false;
        }
        at = space(at + 1, end);
        const char *value_end = skip_value(at, end);
        if (value_end == NULL) {
            return false;
        }
        if ((size_t)(name_end - 1 - name) == key_len && memcmp(name, key, key_len) == 0) {
            *value = (aka_json_t){.at = at, .end = value_end};
            return true;
        }
        at = space(value_end, end);
        if (at >= end || *at != ',') {
            return false;
        }
        at++;
    }
}

bool aka_json_array(aka_json_t array, aka_json_t *walk)
{
    if (array.at == NULL) {
        return false;
    }
    const char *at = space(array.at, array.end);
    if (at >= array.end || *at != '[') {
        return false;
    }
    *walk = (aka_json_t){.at = at + 1, .end = array.end};
    return true;
}

bool aka_json_next(aka_json_t *walk, aka_json_t *element)
{
    const char *at = space(walk->at, walk->end);
    if (at < walk->end && *at == ',') {
        at = space(at + 1, walk->end);
    }
    if (at >= walk->end || *at == ']') {
        return false;
    }
    const char *element_end = skip_value(at, walk->end);
    if (element_end == NULL || element_end == at) {
        return false;
    }
    *element = (aka_json_t){.at = at, .end = element_end};
    walk->at = element_end;
    return true;
}

bool aka_json_int(aka_json_t value, long *out)
{
    const char *at = value.at;
    if (at == NULL || at >= value.end) {
        return false;
    }
    const bool negative = *at == '-';
    at += negative;
    long number = 0;
    const char *first = at;
    for (; at < value.end && *at >= '0' && *at <= '9'; at++) {
        number = number < NUMBER_MAX / 10 ? number * 10 + (*at - '0') : NUMBER_MAX;
    }
    if (at == first) {
        return false;
    }
    *out = negative ? -number : number;
    return true;
}

bool aka_json_bool(aka_json_t value, bool *out)
{
    if (value.at == NULL) {
        return false;
    }
    const size_t len = (size_t)(value.end - value.at);
    if (len == 4 && memcmp(value.at, "true", len) == 0) {
        *out = true;
        return true;
    }
    if (len == 5 && memcmp(value.at, "false", len) == 0) {
        *out = false;
        return true;
    }
    return false;
}

// Bytes of the UTF-8 character that starts with `lead`.
static size_t utf8_len(unsigned char lead)
{
    return lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1;
}

static char unescape(const char **at, const char *end)
{
    const char c = *(*at)++;
    switch (c) {
    case 'n':
    case 'r':
    case 't':
    case 'b':
    case 'f':
        return ' ';
    case 'u': {
        unsigned code = 0;
        for (int i = 0; i < 4 && *at < end; i++, (*at)++) {
            const char h = **at;
            const unsigned digit = h >= '0' && h <= '9'   ? (unsigned)(h - '0')
                                   : h >= 'a' && h <= 'f' ? (unsigned)(h - 'a' + 10)
                                   : h >= 'A' && h <= 'F' ? (unsigned)(h - 'A' + 10)
                                                          : 0;
            code = code * 16 + digit;
        }
        return code >= 0x20 && code < 0x7f ? (char)code : '?';
    }
    default:
        return c; // '"', '\\' and '/'
    }
}

bool aka_json_string(aka_json_t value, char *out, size_t size)
{
    if (size == 0 || value.at == NULL || value.end - value.at < 2 || *value.at != '"') {
        return false;
    }
    const char *at = value.at + 1;
    const char *end = value.end - 1; // the closing quote
    size_t used = 0;
    while (at < end) {
        if (*at == '\\') {
            at++;
            if (at >= end) {
                break;
            }
            if (used + 1 >= size) {
                break;
            }
            out[used++] = unescape(&at, end);
            continue;
        }
        const size_t len = utf8_len((unsigned char)*at);
        if (used + len >= size || len > (size_t)(end - at)) {
            break;
        }
        memcpy(out + used, at, len);
        used += len;
        at += len;
    }
    out[used] = '\0';
    return true;
}
