// Native FLAC files and streams, behind aka_codec. Plain C, tested on the host.
#include <string.h>

#include "aka_codec.h"
#include "aka_flac_core.h"

#define MAGIC "fLaC"
#define MAGIC_BYTES 4

// A file cut inside its magic is recognised too, and then called truncated.
static bool flac_probe(const uint8_t *head, size_t len)
{
    return len > 0 && memcmp(head, MAGIC, len < MAGIC_BYTES ? len : MAGIC_BYTES) == 0;
}

static esp_err_t flac_open(aka_src_t *src, void **state)
{
    aka_flac_core_t *core = NULL;
    const esp_err_t err = aka_flac_core_open(src, &core);
    *state = core;
    return err;
}

static esp_err_t flac_info(void *state, aka_codec_info_t *info)
{
    aka_flac_core_info(state, info);
    return ESP_OK;
}

static esp_err_t flac_read(void *state, int32_t *frames, size_t max_frames, size_t *got)
{
    aka_flac_core_t *core = state;
    aka_codec_info_t info;
    aka_flac_core_info(core, &info);
    size_t done = 0;
    esp_err_t err = ESP_OK;
    while (done < max_frames) {
        if (aka_flac_core_pending(core) == 0) {
            // What follows the declared length, a tag say, is not looked at.
            if (info.total_frames != 0 && aka_flac_core_position(core) >= info.total_frames) {
                break;
            }
            bool end = false;
            err = aka_flac_core_next(core, true, &end);
            if (err == ESP_OK && end && info.total_frames != 0) {
                err = ESP_ERR_INVALID_SIZE;
            }
            if (err != ESP_OK || end) {
                break;
            }
        }
        done += aka_flac_core_take(core, frames + done * AKA_CODEC_CHANNELS_MAX, max_frames - done);
    }
    *got = done;
    return err;
}

static esp_err_t flac_seek(void *state, uint64_t frame, uint64_t *got)
{
    aka_codec_info_t info;
    aka_flac_core_info(state, &info);
    if (info.total_frames != 0 && frame > info.total_frames) {
        frame = info.total_frames;
    }
    const esp_err_t err = aka_flac_core_seek(state, frame);
    if (err == ESP_OK) {
        *got = aka_flac_core_position(state);
    }
    return err;
}

static void flac_close(void *state)
{
    aka_flac_core_close(state);
}

static const struct aka_decoder_ops flac_ops = {.open = flac_open,
                                                .info = flac_info,
                                                .read = flac_read,
                                                .seek = flac_seek,
                                                .close = flac_close};

AKA_DECODER(flac, "flac", "audio/flac", flac_probe, &flac_ops);
