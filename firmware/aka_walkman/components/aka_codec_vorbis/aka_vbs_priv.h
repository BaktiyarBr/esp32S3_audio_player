// What the files of this component share.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_heap_caps.h"

#define AKA_VBS_TAG "codec"
#define AKA_VBS_OUT_CHANNELS 2 // a mono file is duplicated

// Working buffers belong in PSRAM; without it, anywhere will do.
static inline void *aka_vbs_alloc(size_t bytes)
{
    void *memory = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return memory != NULL ? memory : heap_caps_malloc(bytes, MALLOC_CAP_DEFAULT);
}

static inline void *aka_vbs_zalloc(size_t bytes)
{
    void *memory = aka_vbs_alloc(bytes);
    if (memory != NULL) {
        __builtin_memset(memory, 0, bytes);
    }
    return memory;
}

static inline uint32_t aka_vbs_le32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 | (uint32_t)bytes[2] << 16
           | (uint32_t)bytes[3] << 24;
}

static inline uint64_t aka_vbs_le64(const uint8_t *bytes)
{
    return aka_vbs_le32(bytes) | (uint64_t)aka_vbs_le32(bytes + 4) << 32;
}

static inline uint32_t aka_vbs_be16(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 8 | bytes[1];
}
