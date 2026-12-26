// Apple Lossless packets to left-aligned 32-bit stereo frames. The entropy
// coding and the predictor are Apple's (alac/); plain C, tested on the host.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define AKA_ALAC_COOKIE_BYTES 24 // ALACSpecificConfig

typedef struct {
    uint32_t frame_length; // frames of every packet but the last
    uint32_t sample_rate;
    uint16_t max_run;
    uint8_t bit_depth;
    uint8_t pb;
    uint8_t mb;
    uint8_t kb;
    uint8_t channels; // of the file, 1 to 8
} aka_alac_config_t;

typedef struct aka_alac aka_alac_t;

// Reads and checks the big-endian "magic cookie".
esp_err_t aka_alac_config(const uint8_t *cookie, size_t len, aka_alac_config_t *config);

esp_err_t aka_alac_create(const aka_alac_config_t *config, aka_alac_t **out);

// `packet` has AKA_PACKET_PADDING readable zero bytes after `len`. `stereo`
// holds config.frame_length frames. A mono file is duplicated; of more than two
// channels the front left and right pair is kept.
esp_err_t aka_alac_decode(aka_alac_t *alac, uint8_t *packet, size_t len, int32_t *stereo,
                          size_t *frames);

// NULL is allowed.
void aka_alac_destroy(aka_alac_t *alac);
