// aka_codec's stand-in, plus PSRAM and a count of what is allocated.
#pragma once

#include <stdlib.h>

#define MALLOC_CAP_8BIT 1
#define MALLOC_CAP_DMA 2
#define MALLOC_CAP_INTERNAL 4
#define MALLOC_CAP_DEFAULT 8
#define MALLOC_CAP_SPIRAM 16

extern unsigned heap_calls;  // allocations so far
extern unsigned heap_blocks; // not freed yet

static inline void *heap_caps_malloc(size_t size, unsigned caps)
{
    (void)caps;
    void *memory = malloc(size);
    heap_calls++;
    heap_blocks += memory != NULL;
    return memory;
}

static inline void heap_caps_free(void *pointer)
{
    heap_blocks -= pointer != NULL;
    free(pointer);
}
