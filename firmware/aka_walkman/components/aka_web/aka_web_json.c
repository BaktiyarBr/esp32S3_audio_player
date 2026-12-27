#include "aka_web_json.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SPACE " \t\r\n"
#define NUMBER_CHARS "+-.0123456789eE"

static const char *skip(const char *at)
{
    return at + strspn(at, SPACE);
}

static bool four_hex(const char *at, uint32_t *out)
{
    uint32_t code = 0;
    for (int i = 0; i < 4; i++) {
        const char c = at[i];
        int value;
        if (c >= '0' && c <= '9') {
            value = c - '0';
        } else if ((c | 0x20) >= 'a' && (c | 0x20) <= 'f') {
            value = (c | 0x20) - 'a' + 10;
        } else {
            return false;
        }
        code = code << 4 | (uint32_t)value;
    }
    *out = code;
    return true;
}

static size_t utf8(uint32_t code, char out[4])
{
    if (code < 0x80) {
        out[0] = (char)code;
        return 1;
    }
    if (code < 0x800) {
        out[0] = (char)(0xc0 | code >> 6);
        out[1] = (char)(0x80 | (code & 0x3f));
        return 2;
    }
    if (code < 0x10000) {
        out[0] = (char)(0xe0 | code >> 12);
        out[1] = (char)(0x80 | (code >> 6 & 0x3f));
        out[2] = (char)(0x80 | (code & 0x3f));
        return 3;
    }
    out[0] = (char)(0xf0 | code >> 18);
    out[1] = (char)(0x80 | (code >> 12 & 0x3f));
    out[2] = (char)(0x80 | (code >> 6 & 0x3f));
    out[3] = (char)(0x80 | (code & 0x3f));
    return 4;
}

// The code of a \u escape at `*at` (on the 'u'), a pair of them included.
static bool unicode(const char **at, uint32_t *code)
{
    if (!four_hex(*at + 1, code)) {
        return false;
    }
    *at += 5;
    if (*code >= 0xd800 && *code <= 0xdbff) {
        uint32_t low = 0;
        if ((*at)[0] != '\\' || (*at)[1] != 'u' || !four_hex(*at + 2, &low) || low < 0xdc00
            || low > 0xdfff) {
            return false;
        }
        *at += 6;
        *code = 0x10000 + ((*code - 0xd800) << 10) + (low - 0xdc00);
        return true;
    }
    return *code != 0 && (*code < 0xdc00 || *code > 0xdfff);
}

// One escape, `*at` on the character after the backslash.
static size_t escape(const char **at, char out[4])
{
    static const char FROM[] = "\"\\/bfnrt";
    static const char TO[] = "\"\\/\b\f\n\r\t";
    if (**at == 'u') {
        uint32_t code = 0;
        return unicode(at, &code) ? utf8(code, out) : 0;
    }
    const char *found = **at != '\0' ? strchr(FROM, **at) : NULL;
    if (found == NULL) {
        return 0;
    }
    out[0] = TO[found - FROM];
    (*at)++;
    return 1;
}

// A string from its opening quote; returns what follows it, NULL if unsound.
static const char *string(const char *at, char *out, size_t size)
{
    if (*at++ != '"') {
        return NULL;
    }
    size_t used = 0;
    while (*at != '"') {
        char bytes[4] = {*at};
        size_t count = 1;
        if ((unsigned char)*at < 0x20) {
            return NULL; // the end of the text, too
        }
        if (*at == '\\') {
            at++;
            count = escape(&at, bytes);
        } else {
            at++;
        }
        if (count == 0 || used + count >= size) {
            return NULL;
        }
        memcpy(out + used, bytes, count);
        used += count;
    }
    out[used] = '\0';
    return at + 1;
}

static const char *value(const char *at, aka_web_json_member_t *member)
{
    if (*at == '"') {
        member->type = AKA_WEB_JSON_STRING;
        return string(at, member->value, sizeof(member->value));
    }
    const bool yes = strncmp(at, "true", 4) == 0;
    if (yes || strncmp(at, "false", 5) == 0) {
        member->type = AKA_WEB_JSON_BOOL;
        strcpy(member->value, yes ? "1" : "0");
        return at + (yes ? 4 : 5);
    }
    const size_t len = strspn(at, NUMBER_CHARS);
    if (len == 0 || len >= sizeof(member->value)) {
        return NULL;
    }
    member->type = AKA_WEB_JSON_NUMBER;
    memcpy(member->value, at, len);
    member->value[len] = '\0';
    return at + len;
}

static int ended(const char *after)
{
    return *skip(after) == '\0' ? 0 : -1;
}

int aka_web_json_next(aka_web_json_reader_t *reader, aka_web_json_member_t *member)
{
    const char *at = skip(reader->at);
    if (!reader->inside) {
        if (*at != '{') {
            return -1;
        }
        at = skip(at + 1);
        if (*at == '}') {
            return ended(at + 1);
        }
        reader->inside = true;
    } else {
        if (*at == '}') {
            return ended(at + 1);
        }
        if (*at != ',') {
            return -1;
        }
        at = skip(at + 1);
    }
    at = string(at, member->key, sizeof(member->key));
    if (at == NULL) {
        return -1;
    }
    at = skip(at);
    if (*at != ':') {
        return -1;
    }
    at = value(skip(at + 1), member);
    if (at == NULL) {
        return -1;
    }
    reader->at = at;
    return 1;
}

bool aka_web_json_find(const char *text, const char *key, aka_web_json_member_t *member)
{
    aka_web_json_reader_t reader = {.at = text};
    int got;
    bool found = false;
    char wanted_value[AKA_WEB_JSON_VALUE_BYTES];
    aka_web_json_type_t type = AKA_WEB_JSON_STRING;
    while ((got = aka_web_json_next(&reader, member)) == 1) {
        if (strcmp(member->key, key) == 0) {
            found = true;
            type = member->type;
            strcpy(wanted_value, member->value);
        }
    }
    if (got != 0 || !found) {
        return false;
    }
    snprintf(member->key, sizeof(member->key), "%s", key);
    strcpy(member->value, wanted_value);
    member->type = type;
    return true;
}

bool aka_web_json_escape(const char *text, char *out, size_t size)
{
    size_t used = 0;
    for (; *text != '\0'; text++) {
        const unsigned char c = (unsigned char)*text;
        char piece[8] = {(char)c};
        if (c == '"' || c == '\\') {
            snprintf(piece, sizeof(piece), "\\%c", c);
        } else if (c < 0x20) {
            snprintf(piece, sizeof(piece), "\\u%04x", c);
        }
        const size_t len = strlen(piece);
        if (used + len >= size) {
            if (size > 0) {
                out[0] = '\0';
            }
            return false;
        }
        memcpy(out + used, piece, len);
        used += len;
    }
    if (size == 0) {
        return false;
    }
    out[used] = '\0';
    return true;
}
