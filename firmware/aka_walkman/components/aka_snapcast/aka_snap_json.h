// Just enough JSON to read what a Snapcast server sends: find a member, walk an
// array, take a number, a bool or a string. Nothing is allocated and nothing is
// read past the end of the text. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>

// A value, or what is left of an array while it is walked.
typedef struct {
    const char *at;
    const char *end;
} aka_json_t;

// The value of member `key` of the object `object`. False if `object` is not an
// object, has no such member, or is damaged before it.
bool aka_json_member(aka_json_t object, const char *key, aka_json_t *value);
// Start walking `array`, then take one element after the other. False at the
// end, for what is no array and for damage.
bool aka_json_array(aka_json_t array, aka_json_t *walk);
bool aka_json_next(aka_json_t *walk, aka_json_t *element);

// A number without fraction or exponent beyond what is cut off.
bool aka_json_int(aka_json_t value, long *out);
bool aka_json_bool(aka_json_t value, bool *out);
// Unescaped into `out` and terminated; cut at a character boundary if longer.
// Characters outside ASCII written as \uXXXX become '?'.
bool aka_json_string(aka_json_t value, char *out, size_t size);
