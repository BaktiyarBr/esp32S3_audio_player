// The little JSON the API needs: one flat object read, strings written. Plain C,
// tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define AKA_WEB_JSON_KEY_BYTES 32
#define AKA_WEB_JSON_VALUE_BYTES 512 // the longest setting or card path

typedef enum {
    AKA_WEB_JSON_STRING,
    AKA_WEB_JSON_NUMBER,
    AKA_WEB_JSON_BOOL, // value "1" or "0"
} aka_web_json_type_t;

typedef struct {
    char key[AKA_WEB_JSON_KEY_BYTES];
    char value[AKA_WEB_JSON_VALUE_BYTES];
    aka_web_json_type_t type;
} aka_web_json_member_t;

// A position in the text of an object. Start with {.at = text}.
typedef struct {
    const char *at;
    bool inside;
} aka_web_json_reader_t;

// 1: `member` is the next one; 0: the object ended well; -1: this is not a flat
// object of strings, numbers and booleans, or something does not fit.
int aka_web_json_next(aka_web_json_reader_t *reader, aka_web_json_member_t *member);

// The member `key` of the object `text`. false if it is not there or the text is
// not sound.
bool aka_web_json_find(const char *text, const char *key, aka_web_json_member_t *member);

// `text` as the inside of a JSON string. false if it does not fit; `out` is then
// "".
bool aka_web_json_escape(const char *text, char *out, size_t size);
