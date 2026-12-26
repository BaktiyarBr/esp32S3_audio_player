// The packet decoders: Vorbis (Tremor), Opus (libopus) and FLAC (the frame
// decoder of aka_codec_flac). The containers hand them one packet at a time.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

typedef enum {
    AKA_VBS_VORBIS,
    AKA_VBS_OPUS,
    AKA_VBS_FLAC,
} aka_vbs_format_t;

// The setup of a track. Vorbis: the identification and the setup header; Opus:
// OpusHead; FLAC: "fLaC" and the metadata blocks. None is kept by the decoder.
typedef struct {
    aka_vbs_format_t format;
    const uint8_t *head;
    size_t head_len;
    const uint8_t *setup; // Vorbis only
    size_t setup_len;
} aka_vbs_setup_t;

typedef struct aka_vbs_codec aka_vbs_codec_t;

struct aka_vbs_codec_ops {
    // Decodes one packet; what was left of the one before is dropped.
    esp_err_t (*decode)(aka_vbs_codec_t *codec, const uint8_t *data, size_t len);
    // Frames that decode() produced and take() has not handed out.
    uint32_t (*available)(aka_vbs_codec_t *codec);
    // Hands out the next `count` of them as interleaved stereo, left-aligned
    // 32-bit samples; stereo NULL throws them away.
    void (*take)(aka_vbs_codec_t *codec, int32_t *stereo, uint32_t count);
    // How many frames decode() would produce, without decoding. *carry is 0
    // behind a reset() and is kept from packet to packet.
    uint32_t (*measure)(aka_vbs_codec_t *codec, const uint8_t *data, size_t len,
                        uint32_t *carry);
    // For packets that say where they belong: the number of the first frame.
    // NULL for the others; -1 for a packet that does not say.
    int64_t (*number)(const aka_vbs_codec_t *codec, const uint8_t *data, size_t len);
    void (*reset)(aka_vbs_codec_t *codec); // before decoding from somewhere else
    void (*close)(aka_vbs_codec_t *codec);
};

// The first member of every decoder.
struct aka_vbs_codec {
    const struct aka_vbs_codec_ops *ops;
    uint32_t sample_rate;
    uint8_t bit_depth;
    uint32_t delay;        // frames the encoder put in front
    uint32_t preroll;      // frames to decode before the one a seek asks for
    uint64_t total_frames; // as the setup declares it; 0 if it does not
    size_t packet_bytes;   // the largest packet the setup allows; 0 if unknown
    uint32_t grid;         // every packet's output starts at a multiple of this
};

// ESP_ERR_NOT_SUPPORTED, ESP_ERR_NO_MEM or ESP_FAIL for a damaged setup.
esp_err_t aka_vbs_codec_open(const aka_vbs_setup_t *setup, aka_vbs_codec_t **out);

// Each one is aka_vbs_codec_open() for its format.
esp_err_t aka_vbs_vorbis_open(const aka_vbs_setup_t *setup, aka_vbs_codec_t **out);
esp_err_t aka_vbs_opus_open(const aka_vbs_setup_t *setup, aka_vbs_codec_t **out);
esp_err_t aka_vbs_flac_open(const aka_vbs_setup_t *setup, aka_vbs_codec_t **out);
