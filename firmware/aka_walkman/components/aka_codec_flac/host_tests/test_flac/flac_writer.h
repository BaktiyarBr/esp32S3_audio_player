// Writes FLAC files for the tests, with uncompressed (verbatim) frames.
#pragma once

#include <stddef.h>
#include <stdint.h>

#define FLAC_WRITER_BYTES (1024 * 1024)
#define FLAC_WRITER_FRAMES_MAX 64
#define FLAC_WRITER_FRAME_HEADER_BYTES 8 // of the first 128 frames

typedef struct {
    unsigned channels;
    unsigned bits;
    uint32_t rate;
    uint32_t block;    // samples in a frame
    uint32_t samples;  // per channel, in the whole file
    uint32_t declared; // total written into STREAMINFO; 0 is "unknown"
    uint32_t padding;  // bytes of a PADDING block behind STREAMINFO; 0 is none
} flac_spec_t;

typedef struct {
    uint8_t data[FLAC_WRITER_BYTES];
    size_t len;
    size_t header_len; // "fLaC" and the metadata
    size_t frames;
    size_t frame_at[FLAC_WRITER_FRAMES_MAX + 1]; // offsets, and the end
} flac_file_t;

// The sample the file holds, left-aligned as a decoder hands it out.
int32_t flac_sample(const flac_spec_t *spec, unsigned channel, uint32_t index);

void flac_write(flac_file_t *file, const flac_spec_t *spec);
