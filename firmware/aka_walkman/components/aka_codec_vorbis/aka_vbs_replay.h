// A source that has given its first bytes away, to look at them, made whole
// again. For sources that cannot seek back.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_src.h"

#define AKA_VBS_MAGIC_BYTES 4

typedef struct {
    aka_src_t base;
    aka_src_t *inner; // stays the owner's to close
    uint64_t start;   // position of head[0]
    size_t used;      // bytes of head given again
    uint8_t head[AKA_VBS_MAGIC_BYTES];
} aka_vbs_replay_t;

// Reads up to AKA_VBS_MAGIC_BYTES into replay->head, *got of them, and sets
// *src to read the stream from where `inner` was: `inner` itself after seeking
// back, or `replay`.
esp_err_t aka_vbs_replay_peek(aka_vbs_replay_t *replay, aka_src_t *inner, size_t *got,
                              aka_src_t **src);
