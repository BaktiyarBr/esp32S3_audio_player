// Just enough JSON to read the profiles file, over a text in memory. Plain C,
// tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    const char *at;
    bool failed; // the text is not JSON, or not what was asked for
} aka_hp_json_t;

// Skips space and takes `c` if it is next.
bool aka_hp_json_take(aka_hp_json_t *json, char c);
// The same, but its absence fails the parse.
void aka_hp_json_expect(aka_hp_json_t *json, char c);
// A string, unescaped into `out` and cut to fit.
void aka_hp_json_string(aka_hp_json_t *json, char *out, size_t size);
// A number; fails on anything else.
float aka_hp_json_number(aka_hp_json_t *json);
// Any value.
void aka_hp_json_skip(aka_hp_json_t *json);
// Only space may follow.
void aka_hp_json_end(aka_hp_json_t *json);
