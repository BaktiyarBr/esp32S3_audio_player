// A zlib stream, read a piece at a time. The device uses the inflater in ROM
// (aka_inflate_rom.c); the host tests use zlib.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Up to size bytes of compressed data; 0 at its end.
typedef size_t (*aka_inflate_input_t)(void *context, uint8_t *buffer, size_t size);

typedef struct aka_inflate aka_inflate_t;

// NULL without memory.
aka_inflate_t *aka_inflate_new(aka_inflate_input_t input, void *context);

// The next len bytes. False if the data ends or is damaged before them.
bool aka_inflate_read(aka_inflate_t *inflate, uint8_t *out, size_t len);

// NULL is allowed.
void aka_inflate_free(aka_inflate_t *inflate);
