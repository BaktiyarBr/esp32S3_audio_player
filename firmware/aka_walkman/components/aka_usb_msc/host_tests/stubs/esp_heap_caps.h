// Host stand-in: all memory is the same here.
#pragma once

#include <stdlib.h>

#define MALLOC_CAP_DMA 0
#define MALLOC_CAP_INTERNAL 0

#define heap_caps_malloc(bytes, caps) malloc(bytes)
#define heap_caps_free(block) free(block)
