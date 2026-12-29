// From float back to the left-aligned 32-bit samples of the engine.
#pragma once

#include <stdint.h>

#define AKA_DSP_DITHER_SEED 0x9e3779b9u // any value but 0

// How the samples of one stream are rounded.
typedef struct {
    int shift;   // 32 - output bits; 0: no dither
    float scale; // one over the output step
    int32_t min; // in output steps
    int32_t max;
} aka_dsp_quant_t;

static inline aka_dsp_quant_t aka_dsp_quant(int bits)
{
    if (bits <= 0 || bits >= 32) {
        return (aka_dsp_quant_t){.shift = 0, .scale = 1.0f, .min = INT32_MIN, .max = INT32_MAX};
    }
    const int shift = 32 - bits;
    const int32_t max = (int32_t)((1u << (bits - 1)) - 1u);
    return (aka_dsp_quant_t){
        .shift = shift, .scale = 1.0f / (float)(1u << shift), .min = -max - 1, .max = max};
}

// Triangular noise of one output step to either side.
static inline float aka_dsp_tpdf(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return (float)((int32_t)(x & 0xFFFF) - (int32_t)(x >> 16)) * (1.0f / 65536.0f);
}

// `value` is in units of the 32-bit sample. Clipped, and dithered if the output
// has fewer than 32 bits.
static inline int32_t aka_dsp_sample(float value, const aka_dsp_quant_t *quant, uint32_t *dither)
{
    if (quant->shift == 0) {
        // The largest float below 2^31.
        if (value >= 2147483520.0f) {
            return INT32_MAX;
        }
        return value <= -2147483648.0f ? INT32_MIN : (int32_t)value;
    }
    const float steps = value * quant->scale + aka_dsp_tpdf(dither) + 0.5f;
    int32_t rounded;
    if (steps >= (float)quant->max) {
        rounded = quant->max;
    } else if (steps <= (float)quant->min) {
        rounded = quant->min;
    } else {
        rounded = (int32_t)steps; // towards zero
        rounded -= (float)rounded > steps ? 1 : 0;
    }
    return (int32_t)((uint32_t)rounded << quant->shift);
}
