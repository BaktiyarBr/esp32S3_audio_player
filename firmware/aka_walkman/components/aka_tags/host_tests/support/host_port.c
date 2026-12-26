// The host halves of aka_tags: no task to yield, and a PSRAM that tests size.
#include <stdint.h>

#include "aka_tags_io.h"
#include "esp_heap_caps.h"

size_t aka_test_psram_limit = SIZE_MAX;

void aka_tags_yield(void) {}
