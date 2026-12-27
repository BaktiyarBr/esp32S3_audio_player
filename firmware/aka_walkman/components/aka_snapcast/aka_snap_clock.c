#include <string.h>

#include "aka_snap_clock.h"

// Further off than this, the clocks are not the ones the samples were taken
// with: a server that restarted.
#define JUMP_US 1000000

void aka_snap_clock_reset(aka_snap_clock_t *clock)
{
    memset(clock, 0, sizeof(*clock));
}

// Sorted insert: `values` holds `count` numbers, smallest first.
static void insert(int64_t *values, size_t count, int64_t value)
{
    size_t at = count;
    for (; at > 0 && values[at - 1] > value; at--) {
        values[at] = values[at - 1];
    }
    values[at] = value;
}

static int64_t estimate(const aka_snap_clock_t *clock)
{
    int64_t trips[AKA_SNAP_CLOCK_SAMPLES];
    for (size_t i = 0; i < clock->count; i++) {
        insert(trips, i, clock->round_trip[i]);
    }
    const size_t wanted = (clock->count + 3) / 4;
    const int64_t limit = trips[wanted - 1];
    int64_t offsets[AKA_SNAP_CLOCK_SAMPLES];
    size_t used = 0;
    for (size_t i = 0; i < clock->count; i++) {
        if (clock->round_trip[i] <= limit) {
            insert(offsets, used++, clock->offset[i]);
        }
    }
    return offsets[used / 2];
}

void aka_snap_clock_add(aka_snap_clock_t *clock, int64_t c2s_us, int64_t s2c_us)
{
    const int64_t offset = (c2s_us - s2c_us) / 2;
    const int64_t jump = offset - clock->estimate;
    if (clock->count > 0 && (jump > JUMP_US || jump < -JUMP_US)) {
        aka_snap_clock_reset(clock);
    }
    clock->offset[clock->next] = offset;
    clock->round_trip[clock->next] = c2s_us + s2c_us;
    clock->next = (clock->next + 1) % AKA_SNAP_CLOCK_SAMPLES;
    clock->count += clock->count < AKA_SNAP_CLOCK_SAMPLES;
    clock->estimate = estimate(clock);
}

bool aka_snap_clock_offset(const aka_snap_clock_t *clock, int64_t *offset_us)
{
    if (clock->count < AKA_SNAP_CLOCK_SYNCED) {
        return false;
    }
    *offset_us = clock->estimate;
    return true;
}
