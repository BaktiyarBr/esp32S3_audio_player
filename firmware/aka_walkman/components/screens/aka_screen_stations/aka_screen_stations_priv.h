// What the Stations screen needs from the system.
#pragma once

#include <stddef.h>

// PSRAM.
void *aka_screen_stations_port_alloc(size_t bytes);
void aka_screen_stations_port_free(void *memory); // NULL is allowed
const char *aka_screen_stations_port_path(void);
