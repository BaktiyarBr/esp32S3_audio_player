#include <stdlib.h>
#include <string.h>

#include "aka_hp_json.h"

#define UTF8_MAX 4
#define SURROGATE_HIGH 0xD800
#define SURROGATE_LOW 0xDC00
#define SURROGATE_END 0xDFFF

#define DEPTH_MAX 8

static void skip_space(aka_hp_json_t *json)
{
    while (*json->at == ' ' || *json->at == '\t' || *json->at == '\r' || *json->at == '\n') {
        json->at++;
    }
}

bool aka_hp_json_take(aka_hp_json_t *json, char c)
{
    if (json->failed) {
        return false;
    }
    skip_space(json);
    if (*json->at != c) {
        return false;
    }
    json->at++;
    return true;
}

void aka_hp_json_expect(aka_hp_json_t *json, char c)
{
    if (!aka_hp_json_take(json, c)) {
        json->failed = true;
    }
}

// The four digits of a \u escape; -1 if they are not there.
static long hex4(aka_hp_json_t *json)
{
    char hex[5] = {0};
    for (int i = 0; i < 4; i++) {
        if (*json->at == '\0' || strchr("0123456789abcdefABCDEF", *json->at) == NULL) {
            return -1;
        }
        hex[i] = *json->at++;
    }
    return strtol(hex, NULL, 16);
}

// The code point of a \u escape, a surrogate pair taken together; 0 if it is
// none.
static long code_point(aka_hp_json_t *json)
{
    const long first = hex4(json);
    if (first < SURROGATE_HIGH || first > SURROGATE_END) {
        return first > 0 ? first : 0;
    }
    if (first >= SURROGATE_LOW || json->at[0] != '\\' || json->at[1] != 'u') {
        return 0;
    }
    json->at += 2;
    const long second = hex4(json);
    if (second < SURROGATE_LOW || second > SURROGATE_END) {
        return 0;
    }
    return 0x10000 + ((first - SURROGATE_HIGH) << 10) + (second - SURROGATE_LOW);
}

static size_t utf8(long code, char out[UTF8_MAX])
{
    static const unsigned char LEAD[UTF8_MAX] = {0x00, 0xC0, 0xE0, 0xF0};
    const size_t length = code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
    for (size_t i = length - 1; i > 0; i--) {
        out[i] = (char)(0x80 | (code & 0x3F));
        code >>= 6;
    }
    out[0] = (char)(LEAD[length - 1] | code);
    return length;
}

// What follows a backslash, as bytes; 0 if there is no such escape.
static size_t unescaped(aka_hp_json_t *json, char out[UTF8_MAX])
{
    const char c = *json->at++;
    switch (c) {
    case '"':
    case '\\':
    case '/': out[0] = c; return 1;
    case 'b': out[0] = '\b'; return 1;
    case 'f': out[0] = '\f'; return 1;
    case 'n': out[0] = '\n'; return 1;
    case 'r': out[0] = '\r'; return 1;
    case 't': out[0] = '\t'; return 1;
    case 'u': {
        const long code = code_point(json);
        return code > 0 ? utf8(code, out) : 0;
    }
    default: return 0;
    }
}

void aka_hp_json_string(aka_hp_json_t *json, char *out, size_t size)
{
    size_t used = 0;
    aka_hp_json_expect(json, '"');
    while (!json->failed && *json->at != '"') {
        char bytes[UTF8_MAX] = {*json->at};
        size_t length = 1;
        if ((unsigned char)bytes[0] < 0x20) { // the end of the text included
            json->failed = true;
            break;
        }
        json->at++;
        if (bytes[0] == '\\') {
            length = unescaped(json, bytes);
            json->failed = length == 0;
        }
        for (size_t i = 0; i < length && used + 1 < size; i++) {
            out[used++] = bytes[i];
        }
    }
    if (!json->failed) {
        json->at++; // the closing quote
    }
    if (size > 0) {
        out[used] = '\0';
    }
}

float aka_hp_json_number(aka_hp_json_t *json)
{
    if (json->failed) {
        return 0.0f;
    }
    skip_space(json);
    const char *from = json->at;
    // JSON has no "nan", "inf" or hex, which strtof would take.
    if (*from != '-' && (*from < '0' || *from > '9')) {
        json->failed = true;
        return 0.0f;
    }
    const size_t length = strspn(from, "+-.eE0123456789");
    char *end = NULL;
    const float value = strtof(from, &end);
    if (end != from + length) {
        json->failed = true;
        return 0.0f;
    }
    json->at = end;
    return value;
}

static void skip_value(aka_hp_json_t *json, int depth);

static void skip_members(aka_hp_json_t *json, char close, bool named, int depth)
{
    if (aka_hp_json_take(json, close)) {
        return;
    }
    do {
        if (named) {
            char name[1];
            aka_hp_json_string(json, name, sizeof(name));
            aka_hp_json_expect(json, ':');
        }
        skip_value(json, depth);
    } while (aka_hp_json_take(json, ','));
    aka_hp_json_expect(json, close);
}

static void skip_value(aka_hp_json_t *json, int depth)
{
    if (depth >= DEPTH_MAX) {
        json->failed = true;
    }
    if (json->failed) {
        return;
    }
    skip_space(json);
    if (*json->at == '"') {
        char none[1];
        aka_hp_json_string(json, none, sizeof(none));
    } else if (aka_hp_json_take(json, '{')) {
        skip_members(json, '}', true, depth + 1);
    } else if (aka_hp_json_take(json, '[')) {
        skip_members(json, ']', false, depth + 1);
    } else if (strncmp(json->at, "true", 4) == 0 || strncmp(json->at, "null", 4) == 0) {
        json->at += 4;
    } else if (strncmp(json->at, "false", 5) == 0) {
        json->at += 5;
    } else {
        (void)aka_hp_json_number(json);
    }
}

void aka_hp_json_skip(aka_hp_json_t *json)
{
    skip_value(json, 0);
}

void aka_hp_json_end(aka_hp_json_t *json)
{
    skip_space(json);
    if (*json->at != '\0') {
        json->failed = true;
    }
}
