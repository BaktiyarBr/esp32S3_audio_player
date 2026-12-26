// Audio decoders behind one interface. A format is added by registering it in
// its own component, without any edit here:
//
//   static const struct aka_decoder_ops flac_ops = {
//       .open = flac_open, .info = flac_info, .read = flac_read,
//       .seek = flac_seek, .close = flac_close};
//   AKA_DECODER(flac, "flac", "audio/flac", flac_probe, &flac_ops);
//
// and lists aka_codec in its PRIV_REQUIRES.
//
// Errors that every function uses:
//   ESP_ERR_NOT_SUPPORTED  no decoder for it, or a variant the decoder lacks
//   ESP_ERR_INVALID_SIZE   truncated: the stream ends before it should
//   ESP_ERR_NOT_FOUND      no such file
//   ESP_ERR_NO_MEM, ESP_FAIL (read error or damaged data)
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_src.h"
#include "esp_err.h"

#define AKA_CODEC_PROBE_BYTES 64
#define AKA_CODEC_CHANNELS_MAX 2

typedef struct {
    uint32_t sample_rate;
    uint8_t bit_depth;        // of the source material
    uint8_t channels;         // 1 or 2
    uint64_t total_frames;    // 0 if unknown
    uint32_t encoder_delay;   // frames to drop at the start
    uint32_t encoder_padding; // frames to drop at the end
} aka_codec_info_t;

struct aka_decoder_ops {
    // Reads the headers from the current position, the start of the stream, and
    // returns its own state in *state. The source stays open until close() has
    // returned; the decoder must not close it. It may not be seekable.
    esp_err_t (*open)(aka_src_t *src, void **state);
    esp_err_t (*info)(void *state, aka_codec_info_t *info);
    // Up to max_frames frames as interleaved, left-aligned 32-bit samples.
    // ESP_OK with *got == 0 is the end. *got frames are valid with every result.
    esp_err_t (*read)(void *state, int32_t *frames, size_t max_frames, size_t *got);
    // Moves to `frame`, or the nearest earlier one that can be decoded, and
    // returns it in *got. ESP_ERR_NOT_SUPPORTED if the source does not allow it.
    esp_err_t (*seek)(void *state, uint64_t frame, uint64_t *got);
    void (*close)(void *state);
};

// Registry node; only AKA_DECODER creates these.
typedef struct aka_decoder {
    const char *name;
    const char *extensions; // separated by spaces, without dots: "wav wave"
    const char *mime_types; // separated by spaces
    // Whether the first `len` (up to AKA_CODEC_PROBE_BYTES) bytes are this format.
    bool (*probe)(const uint8_t *head, size_t len);
    const struct aka_decoder_ops *ops;
    struct aka_decoder *next;
} aka_decoder_t;

void aka_decoder_register(aka_decoder_t *decoder);

#define AKA_DECODER(name_, extensions_, mime_types_, probe_fn_, ops_)                \
    static aka_decoder_t aka_decoder_node_##name_ = {                                \
        .name = #name_, .extensions = (extensions_), .mime_types = (mime_types_),    \
        .probe = (probe_fn_), .ops = (ops_)};                                        \
    __attribute__((constructor)) static void aka_decoder_register_##name_(void)      \
    {                                                                                \
        aka_decoder_register(&aka_decoder_node_##name_);                             \
    }                                                                                \
    _Static_assert(sizeof(extensions_) > 1, "a decoder needs a file extension")

typedef struct aka_codec aka_codec_t;

// Opens a file, with its extension as the hint.
esp_err_t aka_codec_open(const char *path, aka_codec_t **out);

// Picks a decoder by `hint`, a file extension or a MIME type (NULL if unknown),
// and confirms it by its probe; if another decoder's probe matches instead, that
// one is used. Takes over `src`: it is closed by aka_codec_close(), or here if
// this fails.
esp_err_t aka_codec_open_src(aka_src_t *src, const char *hint, aka_codec_t **out);

const aka_codec_info_t *aka_codec_info(const aka_codec_t *codec);

// As in struct aka_decoder_ops.
esp_err_t aka_codec_read(aka_codec_t *codec, int32_t *frames, size_t max_frames, size_t *got);
esp_err_t aka_codec_seek(aka_codec_t *codec, uint64_t frame, uint64_t *got);

// NULL is allowed.
void aka_codec_close(aka_codec_t *codec);

// Short name of an error for messages: "unsupported", "truncated", ...
const char *aka_codec_err_name(esp_err_t err);
