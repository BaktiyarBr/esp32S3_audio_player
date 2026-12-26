// The equaliser: ten peaking filters in series. Each is a second-order section
// in state-variable form (same response as the usual peaking biquad), which
// stays accurate in float at 32 Hz and 192 kHz and can be changed while it
// runs.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_dsp.h"
#include "aka_dsp_pcm.h"

#define AKA_DSP_EQ_BLOCK 480 // frames converted to float at once

// One band as designed: the frequency term, the damping and how much of the
// band is added. A mix of 0 passes the signal through.
typedef struct {
    float g;
    float k;
    float mix;
} aka_dsp_coef_t;

typedef struct {
    aka_dsp_coef_t now;
    aka_dsp_coef_t target;
    aka_dsp_coef_t step; // per frame
    float a1;            // derived from `now`
    float a2;
    float a3;
    float state[2][2]; // per channel
} aka_dsp_section_t;

typedef struct {
    aka_dsp_section_t section[AKA_DSP_BANDS];
    bool running;       // false: the samples are not touched
    bool stopping;      // ramping to flat, then not running
    uint32_t ramp_left; // frames
    uint32_t dither;
    float work[AKA_DSP_EQ_BLOCK * 2];
} aka_dsp_eq_t;

// Rates the filters are designed for.
bool aka_dsp_eq_rate_supported(uint32_t rate);
// The bands of Flat, Warm, Bass+ or Vocal (anything else: flat).
void aka_dsp_eq_preset_bands(aka_dsp_preset_t preset, aka_dsp_band_t bands[AKA_DSP_BANDS]);
bool aka_dsp_eq_flat(const aka_dsp_band_t bands[AKA_DSP_BANDS]);
// `rate` must be supported.
aka_dsp_coef_t aka_dsp_eq_design(const aka_dsp_band_t *band, uint32_t rate);

void aka_dsp_eq_init(aka_dsp_eq_t *eq);
// Runs with `coefs`, or not at all (`coefs` NULL). The change ramps over
// `ramp_frames` frames; 0: at once, and the filters start empty.
void aka_dsp_eq_set(aka_dsp_eq_t *eq, const aka_dsp_coef_t coefs[AKA_DSP_BANDS],
                    uint32_t ramp_frames);
// Changes `n` stereo frames in place. Not running: leaves every bit.
void aka_dsp_eq_process(aka_dsp_eq_t *eq, int32_t *frames, size_t n, int bits);
