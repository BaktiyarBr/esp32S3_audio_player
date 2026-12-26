// DSD sound data to DoP frames. Plain C, tested on the host.
//
// The file is read in groups of GROUP_BYTES, which hold GROUP_FRAMES frames in
// both formats: a DSF group is one block of each channel, a DFF group holds the
// channels byte by byte.
#include <stdlib.h>

#include "aka_dsd_priv.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#define BLOCK_BYTES 4096 // of one channel in a DSF group
#define GROUP_BYTES (BLOCK_BYTES * AKA_DSD_CHANNELS)
#define BYTES_PER_FRAME (AKA_DSD_BITS_PER_FRAME / 8) // of one channel
#define GROUP_FRAMES (BLOCK_BYTES / BYTES_PER_FRAME)
#define NO_GROUP UINT64_MAX
#define DSD_SILENCE 0x69 // as many ones as zeros
#define MARKER_EVEN 0x05u
#define MARKER_ODD 0xFAu

struct aka_dsd_stream {
    aka_src_t *src;
    aka_dsd_info_t info;
    uint64_t frame;  // of the next read
    uint64_t sent;   // frames handed out: the markers follow it, across seeks too
    uint64_t group;  // in `data`, or NO_GROUP
    size_t filled;   // bytes of `data` that the file had
    uint8_t data[GROUP_BYTES];
};

static uint32_t marker(uint64_t frame)
{
    return (frame & 1) != 0 ? MARKER_ODD : MARKER_EVEN;
}

// `first` holds the older eight bits, its most significant bit the oldest.
static int32_t dop_word(uint64_t frame, uint8_t first, uint8_t second)
{
    return (int32_t)(marker(frame) << 24 | (uint32_t)first << 16 | (uint32_t)second << 8);
}

void aka_dsd_fill_silence(int32_t *frames, size_t n, uint64_t first)
{
    for (size_t i = 0; i < n; i++) {
        const int32_t word = dop_word(first + i, DSD_SILENCE, DSD_SILENCE);
        frames[i * AKA_DSD_CHANNELS] = word;
        frames[i * AKA_DSD_CHANNELS + 1] = word;
    }
}

bool aka_dsd_markers_ok(const int32_t *frames, size_t n)
{
    if (n == 0) {
        return false;
    }
    uint32_t expected = (uint32_t)frames[0] >> 24;
    if (expected != MARKER_EVEN && expected != MARKER_ODD) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        for (int c = 0; c < AKA_DSD_CHANNELS; c++) {
            if ((uint32_t)frames[i * AKA_DSD_CHANNELS + c] >> 24 != expected) {
                return false;
            }
        }
        expected ^= MARKER_EVEN ^ MARKER_ODD;
    }
    return true;
}

uint32_t aka_dsd_carrier_rate(const aka_dsd_info_t *info)
{
    return info->dsd_rate / AKA_DSD_BITS_PER_FRAME;
}

static uint64_t channel_bytes(const aka_dsd_info_t *info)
{
    return info->sample_frames / 8 + (info->sample_frames % 8 != 0);
}

uint64_t aka_dsd_total_frames(const aka_dsd_info_t *info)
{
    const uint64_t bytes = channel_bytes(info);
    return bytes / BYTES_PER_FRAME + (bytes % BYTES_PER_FRAME != 0);
}

const aka_dsd_info_t *aka_dsd_stream_info(const aka_dsd_stream_t *stream)
{
    return &stream->info;
}

esp_err_t aka_dsd_stream_open(aka_src_t *src, aka_dsd_stream_t **out, const char **why)
{
    *out = NULL;
    aka_dsd_info_t info;
    esp_err_t err = aka_dsd_parse(src, &info, why);
    if (err != ESP_OK) {
        if (*why != NULL) {
            ESP_LOGE(AKA_DSD_TAG, "%s", *why);
        }
        return err;
    }
    aka_dsd_stream_t *stream =
        heap_caps_malloc(sizeof(*stream), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (stream == NULL) {
        stream = heap_caps_malloc(sizeof(*stream), MALLOC_CAP_DEFAULT);
    }
    if (stream == NULL) {
        return ESP_ERR_NO_MEM;
    }
    stream->src = src;
    stream->info = info;
    stream->frame = 0;
    stream->sent = 0;
    stream->group = NO_GROUP;
    stream->filled = 0;
    *out = stream;
    return ESP_OK;
}

static esp_err_t load_group(aka_dsd_stream_t *stream, uint64_t group)
{
    if (group == stream->group) {
        return ESP_OK;
    }
    stream->group = NO_GROUP;
    esp_err_t err =
        aka_src_seek_to(stream->src, stream->info.data_offset + group * GROUP_BYTES);
    if (err == ESP_OK) {
        err = aka_src_read_full(stream->src, stream->data, GROUP_BYTES, &stream->filled);
    }
    if (err == ESP_OK) {
        stream->group = group;
    }
    return err;
}

// Byte `at` of a channel within the loaded group, oldest bit on top. Past the
// end of the sound data it is silence; false if the file should have had it.
static bool sound_byte(const aka_dsd_stream_t *stream, int channel, size_t at, uint8_t *byte)
{
    const bool dsf = stream->info.format == AKA_DSD_DSF;
    if (stream->group * BLOCK_BYTES + at >= channel_bytes(&stream->info)) {
        *byte = DSD_SILENCE;
        return true;
    }
    const size_t index = dsf ? (size_t)channel * BLOCK_BYTES + at
                             : at * AKA_DSD_CHANNELS + (size_t)channel;
    if (index >= stream->filled) {
        return false;
    }
    uint8_t value = stream->data[index];
    if (dsf) { // least significant bit first: turn it round
        value = (uint8_t)((value & 0xF0) >> 4 | (value & 0x0F) << 4);
        value = (uint8_t)((value & 0xCC) >> 2 | (value & 0x33) << 2);
        value = (uint8_t)((value & 0xAA) >> 1 | (value & 0x55) << 1);
    }
    *byte = value;
    return true;
}

static bool pack_frame(const aka_dsd_stream_t *stream, int32_t *frame)
{
    const size_t at = (size_t)(stream->frame % GROUP_FRAMES) * BYTES_PER_FRAME;
    for (int c = 0; c < AKA_DSD_CHANNELS; c++) {
        uint8_t first = 0;
        uint8_t second = 0;
        if (!sound_byte(stream, c, at, &first) || !sound_byte(stream, c, at + 1, &second)) {
            return false;
        }
        frame[c] = dop_word(stream->sent, first, second);
    }
    return true;
}

esp_err_t aka_dsd_stream_read(aka_dsd_stream_t *stream, int32_t *frames, size_t max_frames,
                              size_t *got)
{
    const uint64_t total = aka_dsd_total_frames(&stream->info);
    size_t done = 0;
    esp_err_t err = ESP_OK;
    while (done < max_frames && stream->frame < total) {
        err = load_group(stream, stream->frame / GROUP_FRAMES);
        if (err == ESP_OK && !pack_frame(stream, &frames[done * AKA_DSD_CHANNELS])) {
            err = ESP_ERR_INVALID_SIZE;
        }
        if (err != ESP_OK) {
            break;
        }
        done++;
        stream->frame++;
        stream->sent++;
    }
    *got = done;
    if (err == ESP_OK && done == 0 && stream->info.truncated) {
        return ESP_ERR_INVALID_SIZE;
    }
    return err;
}

esp_err_t aka_dsd_stream_seek(aka_dsd_stream_t *stream, uint64_t frame, uint64_t *got)
{
    const uint64_t total = aka_dsd_total_frames(&stream->info);
    const uint64_t target = frame < total ? frame : total;
    const bool backwards = target / GROUP_FRAMES < stream->frame / GROUP_FRAMES;
    if (backwards && !stream->src->seekable) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    stream->frame = target;
    *got = target;
    return ESP_OK;
}

void aka_dsd_stream_close(aka_dsd_stream_t *stream)
{
    heap_caps_free(stream);
}
