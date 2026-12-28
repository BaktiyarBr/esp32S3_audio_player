// The built-in alarm tone as a byte source (aka_clock_tone.c).
#pragma once

#include <stdint.h>

#include "aka_src.h"

#define AKA_CLOCK_TONE_HEADER_BYTES 44

typedef struct {
    aka_src_t src; // first
    uint32_t at;
    uint8_t header[AKA_CLOCK_TONE_HEADER_BYTES];
    int16_t wave[48];
} aka_clock_tone_t;

// Sets `tone` up and returns it as a source; `close` frees it.
aka_src_t *aka_clock_tone_init(aka_clock_tone_t *tone, void (*close)(aka_src_t *src));
