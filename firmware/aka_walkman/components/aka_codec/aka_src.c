// Helpers for byte sources. Plain C, tested on the host.
#include <stdlib.h>
#include <string.h>

#include "aka_codec_priv.h"

#define SKIP_BYTES 512

esp_err_t aka_src_read_full(aka_src_t *src, void *buffer, size_t len, size_t *got)
{
    uint8_t *out = buffer;
    size_t total = 0;
    esp_err_t err = ESP_OK;
    while (total < len) {
        const int count = src->read(src, out + total, len - total);
        if (count <= 0) {
            err = count < 0 ? ESP_FAIL : ESP_OK;
            break;
        }
        total += (size_t)count;
    }
    *got = total;
    return err;
}

// Forward only, for a source that cannot seek.
static esp_err_t skip_to(aka_src_t *src, uint64_t offset)
{
    uint8_t scratch[SKIP_BYTES];
    for (uint64_t at = src->tell(src); at < offset; at = src->tell(src)) {
        const uint64_t left = offset - at;
        const int count = src->read(src, scratch,
                                    left < sizeof(scratch) ? (size_t)left : sizeof(scratch));
        if (count <= 0) {
            return count < 0 ? ESP_FAIL : ESP_ERR_INVALID_SIZE;
        }
    }
    return ESP_OK;
}

esp_err_t aka_src_seek_to(aka_src_t *src, uint64_t offset)
{
    if (src->seekable) {
        const int64_t size = src->size(src);
        if (size >= 0 && offset > (uint64_t)size) {
            return ESP_ERR_INVALID_SIZE;
        }
        return src->seek(src, offset);
    }
    if (offset < src->tell(src)) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    return skip_to(src, offset);
}

typedef struct {
    aka_src_t base;
    aka_src_t *inner;
    uint64_t start; // position of head[0] in the inner source
    size_t head_len;
    size_t used; // bytes of head already replayed
    uint8_t head[AKA_CODEC_PROBE_BYTES];
} replay_src_t;

static int replay_read(aka_src_t *src, void *buffer, size_t len)
{
    replay_src_t *replay = (replay_src_t *)src;
    const size_t left = replay->head_len - replay->used;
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
    const replay_src_t *replay = (const replay_src_t *)src;
    if (replay->used < replay->head_len) {
        return replay->start + replay->used;
    }
    return replay->inner->tell(replay->inner);
}

static int64_t replay_size(aka_src_t *src)
{
    const replay_src_t *replay = (const replay_src_t *)src;
    return replay->inner->size(replay->inner);
}

static void replay_close(aka_src_t *src)
{
    replay_src_t *replay = (replay_src_t *)src;
    replay->inner->close(replay->inner);
    free(replay);
}

aka_src_t *aka_src_replay(aka_src_t *inner, const uint8_t *head, size_t len)
{
    replay_src_t *replay = calloc(1, sizeof(*replay));
    if (replay == NULL || len > sizeof(replay->head)) {
        free(replay);
        return NULL;
    }
    *replay = (replay_src_t){
        .base = {.read = replay_read,
                 .tell = replay_tell,
                 .size = replay_size,
                 .close = replay_close,
                 .seekable = false},
        .inner = inner,
        .start = inner->tell(inner) - len,
        .head_len = len,
    };
    memcpy(replay->head, head, len);
    return &replay->base;
}
