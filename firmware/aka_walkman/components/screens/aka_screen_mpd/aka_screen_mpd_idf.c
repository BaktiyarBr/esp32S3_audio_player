// The MPD screen on the board.
#include "aka_screen_mpd_priv.h"
#include "esp_heap_caps.h"

void *aka_screen_mpd_port_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void aka_screen_mpd_port_free(void *memory)
{
    heap_caps_free(memory);
}
