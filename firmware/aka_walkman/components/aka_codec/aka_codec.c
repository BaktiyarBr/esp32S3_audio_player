// Opening a stream with the right decoder. Plain C, tested on the host.
#include <stdlib.h>
#include <string.h>

#include "aka_codec_priv.h"
#include "esp_log.h"

struct aka_codec {
    const aka_decoder_t *decoder;
    aka_src_t *src;
    void *state;
    aka_codec_info_t info;
};

const char *aka_codec_err_name(esp_err_t err)
{
    switch (err) {
    case ESP_ERR_NOT_SUPPORTED: return "unsupported";
    case ESP_ERR_INVALID_SIZE: return "truncated";
    case ESP_ERR_NOT_FOUND: return "not found";
    case ESP_ERR_NO_MEM: return "no memory";
    case ESP_FAIL: return "read failed";
    default: return esp_err_to_name(err);
    }
}

// Reads the first bytes for the probes and puts the stream back at its start,
// wrapping *src if it cannot seek.
static esp_err_t peek(aka_src_t **src, uint8_t *head, size_t *len)
{
    const uint64_t start = (*src)->tell(*src);
    esp_err_t err = aka_src_read_full(*src, head, AKA_CODEC_PROBE_BYTES, len);
    if (err != ESP_OK) {
        return err;
    }
    if ((*src)->seekable) {
        return (*src)->seek(*src, start);
    }
    aka_src_t *replay = aka_src_replay(*src, head, *len);
    if (replay == NULL) {
        return ESP_ERR_NO_MEM;
    }
    *src = replay;
    return ESP_OK;
}

static esp_err_t check_info(aka_codec_t *codec)
{
    esp_err_t err = codec->decoder->ops->info(codec->state, &codec->info);
    if (err != ESP_OK) {
        return err;
    }
    const bool usable = codec->info.sample_rate > 0 && codec->info.channels > 0
                        && codec->info.channels <= AKA_CODEC_CHANNELS_MAX;
    return usable ? ESP_OK : ESP_ERR_NOT_SUPPORTED;
}

// Probes and opens the decoder of an allocated codec.
static esp_err_t start(aka_codec_t *codec, const char *hint)
{
    uint8_t head[AKA_CODEC_PROBE_BYTES];
    size_t len = 0;
    esp_err_t err = peek(&codec->src, head, &len);
    if (err != ESP_OK) {
        return err;
    }
    if (len == 0) {
        ESP_LOGE(AKA_CODEC_TAG, "error empty");
        return ESP_ERR_INVALID_SIZE;
    }
    const aka_decoder_t *decoder = aka_codec_pick(hint, head, len);
    if (decoder == NULL) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    err = decoder->ops->open(codec->src, &codec->state);
    if (err != ESP_OK) {
        return err;
    }
    codec->decoder = decoder; // from here on close() must run
    return check_info(codec);
}

esp_err_t aka_codec_open_src(aka_src_t *src, const char *hint, aka_codec_t **out)
{
    if (src == NULL || out == NULL) {
        if (src != NULL) {
            src->close(src);
        }
        return ESP_ERR_INVALID_ARG;
    }
    *out = NULL;
    aka_codec_t *codec = calloc(1, sizeof(*codec));
    if (codec == NULL) {
        src->close(src);
        return ESP_ERR_NO_MEM;
    }
    codec->src = src;
    esp_err_t err = start(codec, hint);
    if (err != ESP_OK) {
        aka_codec_close(codec);
        return err;
    }
    *out = codec;
    return ESP_OK;
}

// The part after the last dot of the file name, or NULL.
static const char *extension_of(const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *dot = strrchr(slash == NULL ? path : slash, '.');
    return dot == NULL || dot[1] == '\0' ? NULL : dot + 1;
}

esp_err_t aka_codec_open(const char *path, aka_codec_t **out)
{
    if (path == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = NULL;
    aka_src_t *src = NULL;
    esp_err_t err = aka_src_file_open(path, &src);
    if (err != ESP_OK) {
        return err;
    }
    return aka_codec_open_src(src, extension_of(path), out);
}

const aka_codec_info_t *aka_codec_info(const aka_codec_t *codec)
{
    return &codec->info;
}

esp_err_t aka_codec_read(aka_codec_t *codec, int32_t *frames, size_t max_frames, size_t *got)
{
    *got = 0;
    return codec->decoder->ops->read(codec->state, frames, max_frames, got);
}

esp_err_t aka_codec_seek(aka_codec_t *codec, uint64_t frame, uint64_t *got)
{
    return codec->decoder->ops->seek(codec->state, frame, got);
}

void aka_codec_close(aka_codec_t *codec)
{
    if (codec == NULL) {
        return;
    }
    if (codec->decoder != NULL) {
        codec->decoder->ops->close(codec->state);
    }
    codec->src->close(codec->src);
    free(codec);
}
