// The counters of stubs/esp_heap_caps.h.
#include "esp_heap_caps.h"

unsigned heap_calls;
unsigned heap_blocks;
unsigned heap_fail_at;
size_t heap_free_bytes = 8 * 1024 * 1024;
