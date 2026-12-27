// Which files are spoken: those under <root>/Podcasts and <root>/Audiobooks,
// and those in or below a folder that holds a file called ".spoken". Plain C,
// tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define SPK_PATH_BYTES 512 // with the terminator, as the library has it
#define SPK_MARKER ".spoken"

// Looks for marker files on the card, so not for the UI task.
bool spk_path_spoken(const char *root, const char *path);
// By name alone: Podcasts or Audiobooks.
bool spk_path_in_spoken_root(const char *root, const char *path);
