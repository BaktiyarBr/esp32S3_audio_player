// The glyph tables of aka_lcd_type.c, written by tools/gen_type.js.
#pragma once

#include <stddef.h>
#include <stdint.h>

#define AKA_TYPE_ROWS 7
#define AKA_TYPE_PARTS 3 // glyphs one character can turn into ("...")

typedef struct {
    uint8_t width;
    uint16_t rows[AKA_TYPE_ROWS]; // the leftmost pixel in bit width - 1
} aka_type_glyph_t;

typedef struct {
    uint8_t glyph;
    uint8_t up;   // of aka_type_marks_above; 0: none
    uint8_t down; // of aka_type_marks_below; 0: none
} aka_type_part_t;

typedef struct {
    uint16_t codepoint;
    uint8_t count;
    aka_type_part_t parts[AKA_TYPE_PARTS];
} aka_type_char_t;

typedef struct {
    uint16_t codepoint;
    uint8_t mark;
} aka_type_combining_t;

extern const aka_type_glyph_t aka_type_bold_glyphs[];
extern const aka_type_glyph_t aka_type_mini_glyphs[];
extern const uint16_t aka_type_stretch_columns[];
extern const aka_type_glyph_t aka_type_marks_above[];
extern const aka_type_glyph_t aka_type_marks_below[];
extern const aka_type_char_t aka_type_chars[]; // sorted by code point
extern const size_t aka_type_char_count;
extern const uint8_t aka_type_box_glyph;
// Ended by {0, 0}.
extern const aka_type_combining_t aka_type_combining_above[];
extern const aka_type_combining_t aka_type_combining_below[];
