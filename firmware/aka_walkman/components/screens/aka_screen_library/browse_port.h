// What the browse screens and their files need from the device. browse_port.c
// is the only file that is not built on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>

// The card's mount point, "/sdcard".
const char *aka_browse_port_root(void);
bool aka_browse_port_card(void);
// PSRAM. NULL when there is none left.
void *aka_browse_port_alloc(size_t bytes);
void aka_browse_port_free(void *pointer);
// Guards the favourites and playlist files: the console and the UI both write.
void aka_browse_port_lock(void);
void aka_browse_port_unlock(void);
