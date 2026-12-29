// Plain C, tested on the host.
#include <string.h>

#include "aka_vbs_replay.h"

static int replay_read(aka_src_t *src, void *buffer, size_t len)
{
    aka_vbs_replay_t *replay = (aka_vbs_replay_t *)src;
    const size_t left = AKA_VBS_MAGIC_BYTES - replay->used;
    if (left == 0) {
        return replay->inner->read(replay->inner, buffer, len);
    }
    const size_t count = len < left ? len : left;
    memcpy(buffer, replay->head + replay->used, count);
    replay->used += count;
    return (int)count;
}

static uint64_t replay_tell(aka_src_t *src)
{
    const aka_vbs_replay_t *replay = (const aka_vbs_replay_t *)src;
    return replay->used < AKA_VBS_MAGIC_BYTES ? replay->start + replay->used
                                              : replay->inner->tell(replay->inner);
}

static int64_t replay_size(aka_src_t *src)
{
    const aka_vbs_replay_t *replay = (const aka_vbs_replay_t *)src;
    return replay->inner->size(replay->inner);
}

esp_err_t aka_vbs_replay_peek(aka_vbs_replay_t *replay, aka_src_t *inner, size_t *got,
                              aka_src_t **src)
{
    *replay = (aka_vbs_replay_t){
        .base = {.read = replay_read, .tell = replay_tell, .size = replay_size},
        .inner = inner,
        .start = inner->tell(inner),
    };
    *src = inner;
    esp_err_t err = aka_src_read_full(inner, replay->head, AKA_VBS_MAGIC_BYTES, got);
    if (err != ESP_OK) {
        return err;
    }
    if (inner->seekable) {
        return inner->seek(inner, replay->start);
    }
    if (*got == AKA_VBS_MAGIC_BYTES) { // a shorter stream is not opened at all
        *src = &replay->base;
    }
    return ESP_OK;
}
