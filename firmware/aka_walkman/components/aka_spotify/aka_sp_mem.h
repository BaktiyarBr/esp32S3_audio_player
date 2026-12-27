// The receiver's memory: from PSRAM on the board, whatever the size (malloc
// keeps everything up to 16 KB in internal RAM, which is the scarce one). On the
// host it is the C library's. Freed with free().
#pragma once

#include <stdlib.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"

#define AKA_SP_MEM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

static inline void *aka_sp_malloc(size_t bytes)
{
    return heap_caps_malloc(bytes, AKA_SP_MEM_CAPS);
}

static inline void *aka_sp_calloc(size_t count, size_t bytes)
{
    return heap_caps_calloc(count, bytes, AKA_SP_MEM_CAPS);
}

static inline void *aka_sp_realloc(void *memory, size_t bytes)
{
    return heap_caps_realloc(memory, bytes, AKA_SP_MEM_CAPS);
}
#else
static inline void *aka_sp_malloc(size_t bytes)
{
    return malloc(bytes);
}

static inline void *aka_sp_calloc(size_t count, size_t bytes)
{
    return calloc(count, bytes);
}

static inline void *aka_sp_realloc(void *memory, size_t bytes)
{
    return realloc(memory, bytes);
}
#endif
