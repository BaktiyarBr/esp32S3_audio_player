#include <stdlib.h>
#include <string.h>

#include "aka_hp_json.h"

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

// The character after a backslash; '\0' for one that there is not. A \u escape
// beyond ASCII reads as '?'.
static char unescaped(aka_hp_json_t *json)
{
    const char c = *json->at++;
    switch (c) {
    case '"':
    case '\\':
    case '/': return c;
    case 'b': return '\b';
    case 'f': return '\f';
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    case 'u': {
        char hex[5] = {0};
        for (int i = 0; i < 4; i++) {
            if (*json->at == '\0' || strchr("0123456789abcdefABCDEF", *json->at) == NULL) {
                return '\0';
            }
            hex[i] = *json->at++;
        }
        const long code = strtol(hex, NULL, 16);
        return code > 0 && code < 0x80 ? (char)code : '?';
    }
    default: return '\0';
    }
}

void aka_hp_json_string(aka_hp_json_t *json, char *out, size_t size)
{
    size_t used = 0;
    aka_hp_json_expect(json, '"');
    while (!json->failed && *json->at != '"') {
        char c = *json->at;
        if ((unsigned char)c < 0x20) { // the end of the text included
            json->failed = true;
            break;
        }
        json->at++;
        if (c == '\\') {
            c = unescaped(json);
            json->failed = c == '\0';
        }
        if (used + 1 < size) {
            out[used++] = c;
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
