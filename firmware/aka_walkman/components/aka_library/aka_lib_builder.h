// Shared by the two halves of the index builder.
#pragma once

#include "aka_lib_priv.h"

// A name (and for an album, its album artist) that tracks share.
typedef struct {
    uint32_t text;  // pool offset
    uint32_t other; // pool offset of the album artist, else 0
} aka_lib_row_t;

// The distinct rows, in the order they were first seen.
typedef struct {
    aka_lib_vec_t rows;
    aka_lib_map_t map;
} aka_lib_table_t;

struct aka_lib_builder {
    aka_lib_vec_t pool;
    aka_lib_vec_t tracks; // aka_lib_track_t, with table indices
    aka_lib_map_t texts;  // texts stored once
    aka_lib_table_t artists;
    aka_lib_table_t albums;
    aka_lib_table_t genres;
    aka_lib_table_t folders;
    size_t title_bytes;
};

static inline uint32_t aka_lib_table_count(const aka_lib_table_t *table)
{
    return (uint32_t)(table->rows.used / sizeof(aka_lib_row_t));
}

static inline const aka_lib_row_t *aka_lib_table_rows(const aka_lib_table_t *table)
{
    return (const aka_lib_row_t *)table->rows.data;
}

// Sorts everything and fills the arrays and the pool of `image`, which has room
// for what `header` counts. ESP_ERR_NO_MEM.
esp_err_t aka_lib_builder_sections(const aka_lib_builder_t *builder,
                                   const aka_lib_header_t *header, uint8_t *image);
