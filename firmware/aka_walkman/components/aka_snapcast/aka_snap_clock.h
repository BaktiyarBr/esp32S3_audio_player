// How far the server's clock is from ours, from the answers to time requests.
// Plain C, tested on the host.
//
// One exchange gives `c2s`, the server's receive time minus our send time, and
// `s2c`, our receive time minus the server's send time. Half their difference is
// the offset if both ways took equally long. Wi-Fi often does not, so of the
// last samples only the quickest quarter counts, and of those the middle one.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_SNAP_CLOCK_SAMPLES 64
#define AKA_SNAP_CLOCK_SYNCED 8 // samples before the offset is used

typedef struct {
    int64_t offset[AKA_SNAP_CLOCK_SAMPLES];
    int64_t round_trip[AKA_SNAP_CLOCK_SAMPLES];
    size_t count;
    size_t next;
    int64_t estimate; // server time = our time + estimate
} aka_snap_clock_t;

void aka_snap_clock_reset(aka_snap_clock_t *clock);
void aka_snap_clock_add(aka_snap_clock_t *clock, int64_t c2s_us, int64_t s2c_us);
// False until there are enough samples.
bool aka_snap_clock_offset(const aka_snap_clock_t *clock, int64_t *offset_us);
