// AAC packets to left-aligned 32-bit stereo frames, with FAAD2 (faad2/).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

// 1024 samples, twice that with SBR.
#define AKA_FAAD_FRAMES_MAX 2048

typedef struct aka_faad aka_faad_t;

typedef struct {
    uint32_t sample_rate;
    bool sbr;          // spectral band replication: HE-AAC
    bool upsampled;    // the rate was doubled though there is no SBR
    unsigned channels; // as FAAD2 decodes them
} aka_faad_format_t;

// `config` is an AudioSpecificConfig, or with `adts` the first ADTS frame.
// With `implicit_sbr` a stream of 24 kHz or less whose config does not mention
// SBR is played at twice its rate, ready for SBR in the frames.
esp_err_t aka_faad_open(uint8_t *config, size_t len, bool adts, bool implicit_sbr,
                        aka_faad_t **out);

// One packet. *frames is 0 for the first one after opening, which only fills the
// overlap. `stereo` holds AKA_FAAD_FRAMES_MAX frames. ESP_FAIL on damage.
esp_err_t aka_faad_decode(aka_faad_t *faad, uint8_t *packet, size_t len, int32_t *stereo,
                          size_t *frames);

// What the last decoded packet was; valid after the first one.
const aka_faad_format_t *aka_faad_format(const aka_faad_t *faad);

// After a jump: the packet decoded next only rebuilds the overlap.
void aka_faad_reset(aka_faad_t *faad);

// NULL is allowed.
void aka_faad_close(aka_faad_t *faad);
