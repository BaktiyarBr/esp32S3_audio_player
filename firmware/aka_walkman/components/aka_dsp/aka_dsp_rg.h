// ReplayGain: which gain a track gets, and applying it.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_dsp.h"
#include "aka_dsp_pcm.h"
#include "aka_tags.h"

typedef enum {
    AKA_DSP_RG_FROM_NONE, // no usable tag, or ReplayGain off
    AKA_DSP_RG_FROM_TRACK,
    AKA_DSP_RG_FROM_ALBUM,
} aka_dsp_rg_source_t;

typedef struct {
    float gain; // factor on the samples; 1 leaves them as they are
    float db;   // the same in dB
    aka_dsp_rg_source_t source;
    bool limited; // reduced, so that the peak stays at full scale
} aka_dsp_rg_t;

// A missing or implausible tag counts as none: 0 dB, without the preamp.
aka_dsp_rg_t aka_dsp_rg_gain(aka_dsp_rg_mode_t mode, float preamp_db,
                             const aka_tags_gain_t *track, const aka_tags_gain_t *album);

// The gain on its way to a new value.
typedef struct {
    float now;
    float target;
    float step;    // per frame
    uint32_t left; // frames of the ramp
    uint32_t dither;
} aka_dsp_gain_t;

void aka_dsp_gain_init(aka_dsp_gain_t *gain);
// Over `ramp_frames` frames; 0: at once.
void aka_dsp_gain_set(aka_dsp_gain_t *gain, float target, uint32_t ramp_frames);
// `n` stereo frames of `in` to `out`. A gain of 1 copies them unchanged.
void aka_dsp_gain_apply(aka_dsp_gain_t *gain, const int32_t *in, int32_t *out, size_t n,
                        int bits);
