// FAAD2's allocator, in place of the one in its common.c (renamed away in
// CMakeLists.txt): its working buffers belong in PSRAM.
#include "aka_aac_priv.h"

// As declared in faad2/libfaad/common.h.
void *faad_malloc(size_t size);
void faad_free(void *memory);

void *faad_malloc(size_t size)
{
    return aka_aac_alloc(size);
}

void faad_free(void *memory)
{
    heap_caps_free(memory);
}
