// Host stand-in for esp_heap_caps.h, with what aka_airplay and the decoders use.
#pragma once

#include <stdlib.h>

#define MALLOC_CAP_8BIT 1
#define MALLOC_CAP_DMA 2
#define MALLOC_CAP_INTERNAL 4
#define MALLOC_CAP_DEFAULT 8
#define MALLOC_CAP_SPIRAM 16

static inline void *heap_caps_malloc(size_t size, unsigned caps)
{
    (void)caps;
    return malloc(size);
}

static inline void *heap_caps_malloc_prefer(size_t size, size_t num, ...)
{
    (void)num;
    return malloc(size);
}

static inline void *heap_caps_calloc_prefer(size_t n, size_t size, size_t num, ...)
{
    (void)num;
    return calloc(n, size);
}

static inline void heap_caps_free(void *pointer)
{
    free(pointer);
}
