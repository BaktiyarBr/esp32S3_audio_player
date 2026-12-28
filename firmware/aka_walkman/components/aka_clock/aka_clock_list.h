// The audio files of a folder or an m3u playlist (aka_clock_list.c).
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define AKA_CLOCK_LIST_MAX 500
#define AKA_CLOCK_PATH_MAX 512 // with the terminator

// Takes one file; false: no more are wanted.
typedef bool (*aka_clock_add_fn)(void *ctx, const char *path);

bool aka_clock_is_playlist(const char *path); // .m3u or .m3u8
// Hands over the files of `path`: a folder's in the order of their names, its
// subfolders left out; a playlist's in its order, those that are there. Returns
// how many were taken, at most AKA_CLOCK_LIST_MAX.
size_t aka_clock_list(const char *path, aka_clock_add_fn add, void *ctx);

// PSRAM on the board.
void *aka_clock_port_alloc(size_t bytes);
void aka_clock_port_free(void *memory); // NULL is allowed
