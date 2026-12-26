// Host stand-in for esp_heap_caps.h, with the PSRAM capability the MP3 decoder
// asks for.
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

static inline void heap_caps_free(void *pointer)
{
    free(pointer);
}
