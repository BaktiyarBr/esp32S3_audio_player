// The frame parser of Apple's ALAC decoder (ALACDecoder.cpp, Apache-2.0,
// Copyright (c) 2011 Apple Inc.), rewritten in C for aka_walkman: it checks
// every size it reads from the stream, and writes 32-bit stereo directly.
#include <stdbool.h>
#include <string.h>

#include "aka_aac_priv.h"
#include "aka_alac.h"
#include "alac/ALACBitUtilities.h"
#include "alac/aglib.h"
#include "alac/dplib.h"

#define MIN_FRAME_LENGTH 16
#define MAX_FRAME_LENGTH 16384
#define MAX_CHANNELS 8
#define CHANNELS_7_1 8
#define MAX_KB 14
#define MAX_COEFS 32
// The predictor warms up on up to 31 samples even in a shorter packet.
#define BUFFER_SLACK MAX_COEFS

struct aka_alac {
    aka_alac_config_t config;
    int32_t *mix[2];    // the two channels of an element, before unmixing
    int32_t *predictor; // prediction errors, then the shifted-off low bytes
};

// What an element's header says.
typedef struct {
    unsigned channels; // 1 (SCE, LFE) or 2 (CPE)
    uint32_t samples;
    unsigned shift;      // low bits stored uncompressed beside the rest
    unsigned chan_bits;  // of the predicted values
    bool escape;         // stored as plain samples
    uint32_t mix_bits;
    int32_t mix_res;
    BitBuffer shifted;   // where the shifted-off bits start
} element_t;

typedef struct {
    unsigned mode;
    unsigned den_shift;
    unsigned pb_factor;
    unsigned count;
    int16_t coefs[MAX_COEFS];
} predictor_t;

esp_err_t aka_alac_config(const uint8_t *cookie, size_t len, aka_alac_config_t *config)
{
    if (len < AKA_ALAC_COOKIE_BYTES) {
        return ESP_FAIL;
    }
    const aka_alac_config_t read = {
        .frame_length = (uint32_t)cookie[0] << 24 | (uint32_t)cookie[1] << 16
                        | (uint32_t)cookie[2] << 8 | cookie[3],
        .bit_depth = cookie[5],
        .pb = cookie[6],
        .mb = cookie[7],
        .kb = cookie[8],
        .channels = cookie[9],
        .max_run = (uint16_t)(cookie[10] << 8 | cookie[11]),
        .sample_rate = (uint32_t)cookie[20] << 24 | (uint32_t)cookie[21] << 16
                       | (uint32_t)cookie[22] << 8 | cookie[23],
    };
    const uint8_t compatible_version = cookie[4];
    const bool depth_known = read.bit_depth == 16 || read.bit_depth == 20 || read.bit_depth == 24
                             || read.bit_depth == 32;
    if (compatible_version != 0 || !depth_known || read.channels == 0
        || read.channels > MAX_CHANNELS || read.sample_rate == 0
        || read.frame_length < MIN_FRAME_LENGTH || read.frame_length > MAX_FRAME_LENGTH
        || read.kb == 0 || read.kb > MAX_KB) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    *config = read;
    return ESP_OK;
}

esp_err_t aka_alac_create(const aka_alac_config_t *config, aka_alac_t **out)
{
    *out = NULL;
    aka_alac_t *alac = aka_aac_alloc(sizeof(*alac));
    if (alac == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const size_t bytes = (config->frame_length + BUFFER_SLACK) * sizeof(int32_t);
    *alac = (aka_alac_t){
        .config = *config,
        .mix = {aka_aac_alloc(bytes), aka_aac_alloc(bytes)},
        .predictor = aka_aac_alloc(bytes),
    };
    if (alac->mix[0] == NULL || alac->mix[1] == NULL || alac->predictor == NULL) {
        aka_alac_destroy(alac);
        return ESP_ERR_NO_MEM;
    }
    memset(alac->mix[0], 0, bytes);
    memset(alac->mix[1], 0, bytes);
    memset(alac->predictor, 0, bytes);
    *out = alac;
    return ESP_OK;
}

void aka_alac_destroy(aka_alac_t *alac)
{
    if (alac == NULL) {
        return;
    }
    heap_caps_free(alac->mix[0]);
    heap_caps_free(alac->mix[1]);
    heap_caps_free(alac->predictor);
    heap_caps_free(alac);
}

// Whether `count` more bits can be read.
static bool bits_left(const BitBuffer *bits, uint64_t count)
{
    if (bits->cur >= bits->end) {
        return count == 0;
    }
    return count <= (uint64_t)(bits->end - bits->cur) * 8 - bits->bitIndex;
}

static bool overrun(const BitBuffer *bits)
{
    return bits->cur > bits->end || (bits->cur == bits->end && bits->bitIndex != 0);
}

// Up to 32 bits; BitBufferRead() takes 16 at most.
static uint32_t read_bits(BitBuffer *bits, unsigned count)
{
    if (count <= 16) {
        return BitBufferRead(bits, (uint8_t)count);
    }
    const uint32_t high = BitBufferRead(bits, 16);
    return high << (count - 16) | BitBufferRead(bits, (uint8_t)(count - 16));
}

static int32_t sign_extend(uint32_t value, unsigned bits)
{
    return (int32_t)(value << (32 - bits)) >> (32 - bits);
}

static esp_err_t read_header(const aka_alac_t *alac, BitBuffer *bits, element_t *element)
{
    BitBufferReadSmall(bits, 4); // element instance tag
    if (BitBufferRead(bits, 12) != 0) {
        return ESP_FAIL;
    }
    const uint32_t flags = BitBufferRead(bits, 4);
    const bool partial = (flags >> 3) != 0;
    const unsigned bytes_shifted = (flags >> 1) & 3;
    element->escape = (flags & 1) != 0;
    element->samples = partial ? read_bits(bits, 32) : alac->config.frame_length;
    if (bytes_shifted == 3 || element->samples == 0
        || element->samples > alac->config.frame_length) {
        return ESP_FAIL;
    }
    element->shift = element->escape ? 0 : bytes_shifted * 8;
    // A pair carries one more bit, for the difference of its channels.
    const int chan_bits = element->escape ? alac->config.bit_depth
                                          : (int)alac->config.bit_depth - (int)element->shift
                                                + (int)element->channels - 1;
    if (chan_bits < 1 || chan_bits > 32) {
        return ESP_FAIL;
    }
    element->chan_bits = (unsigned)chan_bits;
    element->mix_bits = 0;
    element->mix_res = 0;
    return ESP_OK;
}

static void read_predictor(BitBuffer *bits, predictor_t *predictor)
{
    uint32_t byte = BitBufferRead(bits, 8);
    predictor->mode = byte >> 4;
    predictor->den_shift = byte & 0xf;
    byte = BitBufferRead(bits, 8);
    predictor->pb_factor = byte >> 5;
    predictor->count = byte & 0x1f;
    for (unsigned i = 0; i < predictor->count; i++) {
        predictor->coefs[i] = (int16_t)BitBufferRead(bits, 16);
    }
}

// Entropy decoding and prediction of one channel into mix[channel].
static esp_err_t decompress(aka_alac_t *alac, BitBuffer *bits, const element_t *element,
                            predictor_t *predictor, unsigned channel)
{
    AGParamRec params;
    uint32_t used = 0;
    const uint32_t pb = (alac->config.pb * predictor->pb_factor) / 4;
    set_ag_params(&params, alac->config.mb, pb, alac->config.kb, element->samples, element->samples,
                  alac->config.max_run);
    if (dyn_decomp(&params, bits, alac->predictor, (int32_t)element->samples,
                   (int32_t)element->chan_bits, &used)
        != ALAC_noErr) {
        return ESP_FAIL;
    }
    if (predictor->mode != 0) { // a first-order pass before the adaptive one
        unpc_block(alac->predictor, alac->predictor, (int32_t)element->samples, NULL, 31,
                   element->chan_bits, 0);
    }
    unpc_block(alac->predictor, alac->mix[channel], (int32_t)element->samples, predictor->coefs,
               (int32_t)predictor->count, element->chan_bits, predictor->den_shift);
    return ESP_OK;
}

static esp_err_t read_compressed(aka_alac_t *alac, BitBuffer *bits, element_t *element)
{
    predictor_t predictors[2];
    element->mix_bits = BitBufferRead(bits, 8);
    const int8_t mix_res = (int8_t)BitBufferRead(bits, 8);
    element->mix_res = element->channels == 2 ? mix_res : 0; // one channel is not mixed
    for (unsigned channel = 0; channel < element->channels; channel++) {
        read_predictor(bits, &predictors[channel]);
    }
    const uint64_t shifted_bits = (uint64_t)element->shift * element->channels * element->samples;
    if (element->mix_bits >= 32 || overrun(bits) || !bits_left(bits, shifted_bits)) {
        return ESP_FAIL;
    }
    element->shifted = *bits;
    BitBufferAdvance(bits, (uint32_t)shifted_bits);
    for (unsigned channel = 0; channel < element->channels; channel++) {
        esp_err_t err = decompress(alac, bits, element, &predictors[channel], channel);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

static esp_err_t read_plain(aka_alac_t *alac, BitBuffer *bits, const element_t *element)
{
    const unsigned width = element->chan_bits;
    if (!bits_left(bits, (uint64_t)width * element->channels * element->samples)) {
        return ESP_FAIL;
    }
    for (uint32_t i = 0; i < element->samples; i++) {
        for (unsigned channel = 0; channel < element->channels; channel++) {
            alac->mix[channel][i] = sign_extend(read_bits(bits, width), width);
        }
    }
    return ESP_OK;
}

// Restores the low bits of one channel of the element and left-aligns it into
// every other word of `out`.
static void write_channel(aka_alac_t *alac, const element_t *element, unsigned channel,
                          int32_t *out)
{
    const unsigned align = 32 - alac->config.bit_depth;
    const uint16_t *low = (const uint16_t *)alac->predictor;
    const int32_t *u = alac->mix[0];
    const int32_t *v = alac->mix[1];
    for (uint32_t i = 0; i < element->samples; i++) {
        uint32_t value = (uint32_t)alac->mix[channel][i];
        if (element->mix_res != 0) { // matrixed stereo
            const int32_t side = (int32_t)((uint32_t)element->mix_res * (uint32_t)v[i]);
            const uint32_t left = (uint32_t)u[i] + (uint32_t)v[i]
                                  - (uint32_t)(side >> element->mix_bits);
            value = channel == 0 ? left : left - (uint32_t)v[i];
        }
        if (element->shift != 0) {
            value = value << element->shift | low[i * element->channels + channel];
        }
        out[i * 2] = (int32_t)(value << align);
    }
}

// Decodes an SCE or CPE element whose first channel is `first` of the file, and
// writes the channels that are wanted as left (wanted[0]) or right (wanted[1]).
static esp_err_t decode_element(aka_alac_t *alac, BitBuffer *bits, element_t *element,
                                unsigned first, const unsigned wanted[2], int32_t *stereo)
{
    esp_err_t err = read_header(alac, bits, element);
    if (err == ESP_OK) {
        err = element->escape ? read_plain(alac, bits, element)
                              : read_compressed(alac, bits, element);
    }
    if (err != ESP_OK) {
        return err;
    }
    if (element->shift != 0) {
        // The predictor buffer is free again; the low bits go there.
        uint16_t *low = (uint16_t *)alac->predictor;
        for (uint32_t i = 0; i < element->samples * element->channels; i++) {
            low[i] = (uint16_t)BitBufferRead(&element->shifted, (uint8_t)element->shift);
        }
    }
    for (unsigned side = 0; side < 2; side++) {
        if (wanted[side] >= first && wanted[side] < first + element->channels) {
            write_channel(alac, element, wanted[side] - first, stereo + side);
        }
    }
    return overrun(bits) ? ESP_FAIL : ESP_OK;
}

// Data stream and fill elements carry no audio.
static esp_err_t skip_element(BitBuffer *bits, uint32_t tag)
{
    uint32_t count = 0;
    if (tag == ID_DSE) {
        BitBufferReadSmall(bits, 4); // element instance tag
        const bool aligned = BitBufferReadOne(bits) != 0;
        count = BitBufferReadSmall(bits, 8);
        if (count == 255) {
            count += BitBufferReadSmall(bits, 8);
        }
        if (aligned) {
            BitBufferByteAlign(bits, 0);
        }
    } else {
        count = BitBufferReadSmall(bits, 4);
        if (count == 15) {
            count += BitBufferReadSmall(bits, 8);
            count -= 1;
        }
    }
    BitBufferAdvance(bits, count * 8);
    return overrun(bits) ? ESP_FAIL : ESP_OK;
}

// The file channels that become left and right. ALAC puts the centre first in
// its surround layouts, and in 7.1 the inner front pair before the outer one.
static void wanted_channels(unsigned channels, unsigned wanted[2])
{
    const unsigned left = channels == CHANNELS_7_1 ? 3 : 1;
    wanted[0] = channels > 2 ? left : 0;
    wanted[1] = channels > 2 ? left + 1 : channels - 1;
}

esp_err_t aka_alac_decode(aka_alac_t *alac, uint8_t *packet, size_t len, int32_t *stereo,
                          size_t *frames)
{
    *frames = 0;
    BitBuffer bits;
    BitBufferInit(&bits, packet, (uint32_t)len);
    unsigned wanted[2];
    wanted_channels(alac->config.channels, wanted);
    unsigned next = 0; // file channel of the next audio element
    uint32_t samples = 0;
    while (next <= wanted[1]) {
        if (bits.cur >= bits.end) {
            return ESP_FAIL;
        }
        const uint32_t tag = BitBufferReadSmall(&bits, 3);
        if (tag == ID_END) {
            break;
        }
        esp_err_t err = ESP_ERR_NOT_SUPPORTED; // coupling and program elements
        if (tag == ID_DSE || tag == ID_FIL) {
            err = skip_element(&bits, tag);
        } else if (tag == ID_SCE || tag == ID_LFE || tag == ID_CPE) {
            element_t element = {.channels = tag == ID_CPE ? 2 : 1};
            if (next + element.channels > alac->config.channels) {
                return ESP_FAIL;
            }
            err = decode_element(alac, &bits, &element, next, wanted, stereo);
            if (err == ESP_OK && samples != 0 && element.samples != samples) {
                return ESP_FAIL;
            }
            samples = element.samples;
            next += element.channels;
        }
        if (err != ESP_OK) {
            return err;
        }
    }
    // Every channel that was asked for has to be there.
    if (next <= wanted[1]) {
        return ESP_FAIL;
    }
    *frames = samples;
    return ESP_OK;
}
