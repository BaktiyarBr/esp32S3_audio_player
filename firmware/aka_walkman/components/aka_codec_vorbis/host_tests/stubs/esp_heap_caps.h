// The stand-in with PSRAM, a count of what is allocated, and a memory that can
// be made to run out.
#pragma once

#include <stdlib.h>

#define MALLOC_CAP_8BIT 1
#define MALLOC_CAP_DMA 2
#define MALLOC_CAP_INTERNAL 4
#define MALLOC_CAP_DEFAULT 8
#define MALLOC_CAP_SPIRAM 16

extern unsigned heap_calls;    // allocations so far
extern unsigned heap_blocks;   // not freed yet
extern unsigned heap_fail_at;  // this call and every later one fails; 0: none
extern size_t heap_free_bytes; // what the next question for free memory is told

static inline void *heap_caps_malloc(size_t size, unsigned caps)
{
    (void)caps;
    heap_calls++;
    if (heap_fail_at != 0 && heap_calls >= heap_fail_at) {
        return NULL;
    }
    void *memory = malloc(size);
    heap_blocks += memory != NULL;
    return memory;
}

static inline void heap_caps_free(void *pointer)
{
    heap_blocks -= pointer != NULL;
    free(pointer);
}

static inline size_t heap_caps_get_free_size(unsigned caps)
{
    (void)caps;
    return heap_free_bytes;
}
