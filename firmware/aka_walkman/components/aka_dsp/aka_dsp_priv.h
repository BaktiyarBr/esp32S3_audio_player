// Parts of aka_dsp that only this component and its tests use.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_dsp.h"
#include "aka_dsp_eq.h"
#include "aka_tags.h"

#define AKA_DSP_TAG "dsp"
#define AKA_DSP_RAMP_PER_S 100 // a change ramps over 1/100 s

// What the two hooks need to know: written by the control side, copied by the
// hooks under the shared lock.
typedef struct {
    uint32_t rate; // of the stream the engine has open; 0: none yet
    int bits;
    uint32_t flags;
    uint32_t streams;      // counts aka_audio_open calls
    aka_dsp_rg_mode_t rg_mode;
    float rg_preamp_db;
    uint32_t eq_changes;   // counts new equaliser settings
    uint32_t eq_restarts;  // counts rate changes: take over at once
    bool eq_active;
    aka_dsp_coef_t coefs[AKA_DSP_BANDS];
} aka_dsp_shared_t;

// ---------------- the tags of a track ----------------

typedef struct {
    aka_tags_gain_t track;
    aka_tags_gain_t album;
} aka_dsp_tags_t;

// For the transform. ask() returns the number of the request, never 0; take()
// waits up to `wait_ms` for its answer. Neither reads the card.
uint32_t aka_dsp_lookup_ask(const char *path);
bool aka_dsp_lookup_take(uint32_t id, uint32_t wait_ms, aka_dsp_tags_t *out);
// For the lookup task, once after each aka_dsp_port_lookup_post.
void aka_dsp_lookup_serve(void);
void aka_dsp_lookup_reset(void);

// ---------------- control side ----------------

// Sets the volume on the DAC and puts both hooks in place.
void aka_dsp_start(void);
// After every aka_audio_open that worked: the stream has this format now.
void aka_dsp_stream_opened(int rate, int bits, uint32_t flags);
// After every aka_cs43131_init that worked: a DAC that was off has come up at
// its own default, so the volume is set again.
void aka_dsp_dac_ready(void);
void aka_dsp_shared_read(aka_dsp_shared_t *out);
// Defaults again (host tests).
void aka_dsp_control_reset(void);

// ---------------- hooks ----------------

// The player's transform (aka_player_transform_fn): ReplayGain.
size_t aka_dsp_transform(void *ctx, const int32_t *in, size_t n, int32_t *out, size_t out_max);
// The engine's process hook (aka_audio_process_fn): the equaliser.
void aka_dsp_process(void *ctx, int32_t *frames, size_t n);
void aka_dsp_hooks_reset(void);
