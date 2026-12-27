// Setting airplay_48k: 44.1 kHz stereo to 48 kHz with a sinc filter (upstream's
// audio-resampler). Plain C, tested on the host.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

// The most frames one call takes, and what it can make of them.
#define AKA_AP_RESAMPLE_IN_MAX 352
#define AKA_AP_RESAMPLE_OUT_MAX 400

typedef struct aka_ap_resample aka_ap_resample_t;

// ESP_ERR_NO_MEM.
esp_err_t aka_ap_resample_create(aka_ap_resample_t **out);

// `n` stereo frames of `in` to at most AKA_AP_RESAMPLE_OUT_MAX left-aligned
// 32-bit stereo frames in `out`; returns how many.
size_t aka_ap_resample_run(aka_ap_resample_t *resample, const int16_t *in, size_t n,
                           int32_t *out);

// Forgets what it holds, after a jump in the stream.
void aka_ap_resample_reset(aka_ap_resample_t *resample);

// NULL is allowed.
void aka_ap_resample_destroy(aka_ap_resample_t *resample);
