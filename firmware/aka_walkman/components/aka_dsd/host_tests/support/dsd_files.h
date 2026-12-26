// Builds small DSF and DFF files for the tests. Sound bytes are given as the
// DAC should get them, oldest bit on top, whatever the file stores.
#pragma once

#include <stddef.h>
#include <stdint.h>

#define DSD_PATH_MAX 256

typedef struct {
    uint32_t rate;
    uint32_t channels;
    size_t bytes; // of sound per channel
    const char *compression; // DFF only; NULL means "DSD "
} dsd_spec_t;

// The sound byte at `index` of a channel.
uint8_t dsd_sound(int channel, size_t index);

// Both write a new temporary file and put its name in `path`.
void dsd_write_dsf(char path[DSD_PATH_MAX], const dsd_spec_t *spec);
void dsd_write_dff(char path[DSD_PATH_MAX], const dsd_spec_t *spec);
// A temporary file with these bytes.
void dsd_write_bytes(char path[DSD_PATH_MAX], const void *data, size_t len);
// Cuts the file to `len` bytes.
void dsd_truncate(const char *path, size_t len);
