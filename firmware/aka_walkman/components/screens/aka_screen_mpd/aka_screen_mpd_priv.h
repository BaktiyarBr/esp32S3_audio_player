// What the MPD screen needs from the system.
#pragma once

#include <stddef.h>

// PSRAM.
void *aka_screen_mpd_port_alloc(size_t bytes);
void aka_screen_mpd_port_free(void *memory); // NULL is allowed
