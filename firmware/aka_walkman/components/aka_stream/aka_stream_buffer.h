// The ring of compressed data between the network and a source, with the places
// where a new decoder is needed and where the title changes. No locking of its
// own. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_stream.h"

#define AKA_BUFFER_BOUNDS 16
#define AKA_BUFFER_TITLES 8

typedef struct {
    uint64_t at;
    char text[AKA_STREAM_TEXT_MAX];
} aka_buffer_title_t;

typedef struct {
    uint8_t *data;
    size_t size;
    uint64_t head; // bytes written so far
    uint64_t tail; // and read
    uint64_t bounds[AKA_BUFFER_BOUNDS];
    size_t bound_count;
    aka_buffer_title_t titles[AKA_BUFFER_TITLES]; // ahead of what is read
    size_t title_count;
    char title[AKA_STREAM_TEXT_MAX]; // at what is read
} aka_buffer_t;

void aka_buffer_init(aka_buffer_t *buffer, uint8_t *memory, size_t size);
// Empties it; the title is kept.
void aka_buffer_clear(aka_buffer_t *buffer);

size_t aka_buffer_used(const aka_buffer_t *buffer);
size_t aka_buffer_free(const aka_buffer_t *buffer);
// Returns how much fitted.
size_t aka_buffer_write(aka_buffer_t *buffer, const uint8_t *data, size_t len);
// Up to the next boundary.
size_t aka_buffer_read(aka_buffer_t *buffer, uint8_t *out, size_t len);

// Marks a boundary behind what has been written.
void aka_buffer_bound(aka_buffer_t *buffer);
// Whether reading has reached one.
bool aka_buffer_at_bound(const aka_buffer_t *buffer);
// Lets reading go on behind it.
void aka_buffer_pass_bound(aka_buffer_t *buffer);

// The title of what is written next.
void aka_buffer_title(aka_buffer_t *buffer, const char *text);
// The title of what has been read last.
const char *aka_buffer_current_title(aka_buffer_t *buffer);
