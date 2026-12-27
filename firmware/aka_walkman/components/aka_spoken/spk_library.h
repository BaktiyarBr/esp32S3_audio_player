// The scan behind aka_spoken_items().
#pragma once

#include "aka_spoken.h"

// Called between folders, so that the caller can do what cannot wait.
typedef void (*spk_library_breathe_fn)(void);

// Reads the card and publishes the list, the two spoken folders first.
void spk_library_scan(const char *root, spk_library_breathe_fn breathe);
