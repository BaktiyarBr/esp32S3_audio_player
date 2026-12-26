// A byte source: a file, or a network stream that another component provides.
// Implement one by putting an aka_src_t first in your own struct and filling in
// every function pointer.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define AKA_SRC_SIZE_UNKNOWN (-1)

typedef struct aka_src aka_src_t;

struct aka_src {
    // Up to len bytes. Returns the count, which may be short, 0 at the end of
    // the stream, or -1 on an error.
    int (*read)(aka_src_t *src, void *buffer, size_t len);
    // To a byte offset from the start. Only called if `seekable`.
    esp_err_t (*seek)(aka_src_t *src, uint64_t offset);
    uint64_t (*tell)(aka_src_t *src);
    // Total bytes, or AKA_SRC_SIZE_UNKNOWN.
    int64_t (*size)(aka_src_t *src);
    // Releases the source and its memory.
    void (*close)(aka_src_t *src);
    bool seekable;
};

// A seekable source over a file. ESP_ERR_NOT_FOUND if there is no such file.
esp_err_t aka_src_file_open(const char *path, aka_src_t **out);

// Reads until len bytes are there or the stream ends; *got below len means the
// end. ESP_FAIL on a read error.
esp_err_t aka_src_read_full(aka_src_t *src, void *buffer, size_t len, size_t *got);

// Moves to `offset`. A source that cannot seek can only move forward, by reading:
// ESP_ERR_NOT_SUPPORTED for a step back. ESP_ERR_INVALID_SIZE if the stream ends
// before the offset.
esp_err_t aka_src_seek_to(aka_src_t *src, uint64_t offset);
