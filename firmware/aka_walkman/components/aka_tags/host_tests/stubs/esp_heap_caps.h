// Host stand-in for esp_heap_caps.h. A test can cap the size of one PSRAM
// allocation to stand for a full PSRAM.
#pragma once

#include <stdint.h>
#include <stdlib.h>

#define MALLOC_CAP_8BIT 1
#define MALLOC_CAP_DMA 2
#define MALLOC_CAP_INTERNAL 4
#define MALLOC_CAP_DEFAULT 8
#define MALLOC_CAP_SPIRAM 16

extern size_t aka_test_psram_limit;

static inline void *heap_caps_malloc(size_t size, unsigned caps)
{
    if ((caps & MALLOC_CAP_SPIRAM) != 0 && size > aka_test_psram_limit) {
        return NULL;
    }
    return malloc(size);
}

static inline void heap_caps_free(void *pointer)
{
    free(pointer);
}
