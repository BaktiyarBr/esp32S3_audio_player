// A resampler for ratios very close to 1: a windowed sinc of 16 taps, at 256
// positions between two samples and interpolated between those. At ratio 1 and
// on a sample it copies. Plain C, tested on the host.
#pragma once

#include <stddef.h>
#include <stdint.h>

#define AKA_SNAP_RESAMPLE_IN_MAX 1024 // frames in one call
#define AKA_SNAP_RESAMPLE_OUT_MAX 1056
#define AKA_SNAP_RESAMPLE_TAPS 16
#define AKA_SNAP_RESAMPLE_PHASES 256

typedef struct {
    float table[(AKA_SNAP_RESAMPLE_PHASES + 1) * AKA_SNAP_RESAMPLE_TAPS];
    // What is left of the input before, then the block in hand.
    int32_t work[(AKA_SNAP_RESAMPLE_TAPS * 2 + AKA_SNAP_RESAMPLE_IN_MAX) * 2];
    size_t held; // frames in `work`
    double pos;  // in `work`, of the next output frame
} aka_snap_resample_t;

// Fills the table; once.
void aka_snap_resample_init(aka_snap_resample_t *resample);
// Before the first block of a stream: what was held is forgotten.
void aka_snap_resample_reset(aka_snap_resample_t *resample);
// Input frames given and not yet passed by the output: the next output frame
// belongs this much before the next input frame.
double aka_snap_resample_pending(const aka_snap_resample_t *resample);
// Takes all of `in` (stereo, at most AKA_SNAP_RESAMPLE_IN_MAX frames), moving
// `step` input frames per output frame (0.99 to 1.01). Returns how many frames
// went to `out`, which has room for AKA_SNAP_RESAMPLE_OUT_MAX.
size_t aka_snap_resample_run(aka_snap_resample_t *resample, const int32_t *in, size_t n,
                             double step, int32_t *out);
