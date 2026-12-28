// The frame decoder: the same core as for files, reading from memory that is
// replaced for every frame. Plain C, tested on the host.
#include <stdlib.h>
#include <string.h>

#include "aka_flac.h"
#include "aka_flac_core.h"

typedef struct {
    aka_src_t base;
    const uint8_t *data;
    size_t len;
    size_t pos;
} memory_src_t;

struct aka_flac_frames {
    memory_src_t src;
    aka_flac_core_t *core;
};

static int memory_read(aka_src_t *src, void *buffer, size_t len)
{
    memory_src_t *memory = (memory_src_t *)src;
    const size_t left = memory->len - memory->pos;
    const size_t count = len < left ? len : left;
    if (count > 0) {
        memcpy(buffer, memory->data + memory->pos, count);
    }
    memory->pos += count;
    return (int)count;
}

static esp_err_t memory_seek(aka_src_t *src, uint64_t offset)
{
    ((memory_src_t *)src)->pos = (size_t)offset;
    return ESP_OK;
}

static uint64_t memory_tell(aka_src_t *src)
{
    return ((const memory_src_t *)src)->pos;
}

static int64_t memory_size(aka_src_t *src)
{
    return (int64_t)((const memory_src_t *)src)->len;
}

static void memory_close(aka_src_t *src)
{
    (void)src; // part of aka_flac_frames
}

static void memory_set(memory_src_t *memory, const uint8_t *data, size_t len)
{
    memory->data = data;
    memory->len = len;
    memory->pos = 0;
}

esp_err_t aka_flac_frames_open(const uint8_t *header, size_t len, aka_flac_frames_t **out)
{
    if (header == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = NULL;
    aka_flac_frames_t *frames = calloc(1, sizeof(*frames));
    if (frames == NULL) {
        return ESP_ERR_NO_MEM;
    }
    frames->src.base = (aka_src_t){.read = memory_read,
                                   .seek = memory_seek,
                                   .tell = memory_tell,
                                   .size = memory_size,
                                   .close = memory_close,
                                   .seekable = true};
    memory_set(&frames->src, header, len);
    const esp_err_t err = aka_flac_core_open(&frames->src.base, &frames->core);
    memory_set(&frames->src, NULL, 0);
    if (err != ESP_OK) {
        free(frames);
        return err;
    }
    *out = frames;
    return ESP_OK;
}

void aka_flac_frames_info(const aka_flac_frames_t *frames, aka_codec_info_t *info)
{
    aka_flac_core_info(frames->core, info);
}

esp_err_t aka_flac_frames_decode(aka_flac_frames_t *frames, const uint8_t *frame, size_t len)
{
    if (frames == NULL || frame == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memory_set(&frames->src, frame, len);
    aka_flac_core_restart(frames->core);
    bool end = false;
    esp_err_t err = aka_flac_core_next(frames->core, false, &end);
    if (err == ESP_OK && end) {
        err = ESP_ERR_INVALID_SIZE; // no frame in it
    }
    memory_set(&frames->src, NULL, 0);
    return err;
}

size_t aka_flac_frames_read(aka_flac_frames_t *frames, int32_t *stereo, size_t max_frames)
{
    return aka_flac_core_take(frames->core, stereo, max_frames);
}

void aka_flac_frames_close(aka_flac_frames_t *frames)
{
    if (frames == NULL) {
        return;
    }
    aka_flac_core_close(frames->core);
    free(frames);
}
