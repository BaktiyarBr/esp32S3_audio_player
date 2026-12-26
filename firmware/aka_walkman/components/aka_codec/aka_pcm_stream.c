// The sample part of the WAV and AIFF decoders. Plain C, tested on the host.
#include <stdlib.h>
#include <string.h>

#include "aka_pcm.h"

// For files with more than two channels, of which the first two are used. Holds
// at least one frame of AKA_PCM_FILE_CHANNELS_MAX channels.
#define SCRATCH_BYTES 768
_Static_assert(SCRATCH_BYTES >= AKA_PCM_FILE_CHANNELS_MAX * 4, "one frame must fit");

static unsigned channels_out(const aka_pcm_t *pcm)
{
    return pcm->file_channels < AKA_CODEC_CHANNELS_MAX ? pcm->file_channels
                                                       : AKA_CODEC_CHANNELS_MAX;
}

static size_t block_bytes(const aka_pcm_t *pcm)
{
    return pcm->file_channels * aka_pcm_sample_bytes(pcm->format);
}

// 0 if unknown.
static uint64_t total_frames(const aka_pcm_t *pcm)
{
    return pcm->data_bytes == AKA_PCM_UNBOUNDED ? 0 : pcm->data_bytes / block_bytes(pcm);
}

esp_err_t aka_pcm_info(void *state, aka_codec_info_t *info)
{
    const aka_pcm_t *pcm = state;
    *info = (aka_codec_info_t){
        .sample_rate = pcm->sample_rate,
        .bit_depth = pcm->bit_depth,
        .channels = (uint8_t)channels_out(pcm),
        .total_frames = total_frames(pcm),
    };
    return ESP_OK;
}

// Reads `count` frames and packs the channels that are used at the start of
// `out`, still in the file's sample format.
static esp_err_t read_packed(aka_pcm_t *pcm, uint8_t *out, size_t count, size_t *got)
{
    const size_t block = block_bytes(pcm);
    const size_t kept = channels_out(pcm) * aka_pcm_sample_bytes(pcm->format);
    size_t bytes = 0;
    if (kept == block) {
        esp_err_t err = aka_src_read_full(pcm->src, out, count * block, &bytes);
        *got = bytes / block;
        return err;
    }
    uint8_t scratch[SCRATCH_BYTES];
    size_t done = 0;
    esp_err_t err = ESP_OK;
    while (done < count && err == ESP_OK) {
        const size_t room = sizeof(scratch) / block;
        const size_t want = count - done < room ? count - done : room;
        err = aka_src_read_full(pcm->src, scratch, want * block, &bytes);
        for (size_t i = 0; i < bytes / block; i++, done++) {
            memcpy(out + done * kept, scratch + i * block, kept);
        }
        if (bytes < want * block) {
            break;
        }
    }
    *got = done;
    return err;
}

esp_err_t aka_pcm_read(void *state, int32_t *frames, size_t max_frames, size_t *got)
{
    aka_pcm_t *pcm = state;
    *got = 0;
    size_t count = max_frames;
    if (pcm->data_bytes != AKA_PCM_UNBOUNDED) {
        const uint64_t total = total_frames(pcm);
        const uint64_t left = total > pcm->frame ? total - pcm->frame : 0;
        if (left == 0) {
            return pcm->cut_short ? ESP_ERR_INVALID_SIZE : ESP_OK;
        }
        count = left < count ? (size_t)left : count;
    }
    size_t read = 0;
    esp_err_t err = read_packed(pcm, (uint8_t *)frames, count, &read);
    aka_pcm_to_s32(frames, frames, read * channels_out(pcm), pcm->format);
    pcm->frame += read;
    *got = read;
    if (err == ESP_OK && read < count && pcm->must_be_complete
        && pcm->data_bytes != AKA_PCM_UNBOUNDED) {
        return ESP_ERR_INVALID_SIZE;
    }
    return err;
}

esp_err_t aka_pcm_seek(void *state, uint64_t frame, uint64_t *got)
{
    aka_pcm_t *pcm = state;
    if (pcm->data_bytes != AKA_PCM_UNBOUNDED && frame > total_frames(pcm)) {
        frame = total_frames(pcm);
    }
    if (frame > UINT32_MAX) { // keeps the offset below from overflowing
        return ESP_ERR_NOT_SUPPORTED;
    }
    esp_err_t err = aka_src_seek_to(pcm->src, pcm->data_offset + frame * block_bytes(pcm));
    if (err != ESP_OK) {
        return err;
    }
    pcm->frame = frame;
    *got = frame;
    return ESP_OK;
}

void aka_pcm_close(void *state)
{
    free(state);
}
