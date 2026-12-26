// What the `tags` command prints.
#pragma once

#include <stdio.h>

#include "esp_err.h"

// Reads the tags and the cover of `path` and writes the lines to `out`:
//   tags: title=<> artist=<> album=<> track=<n>/<m> year=<> genre=<>
//   tags: warn corrupt                   (only for a damaged tag block)
//   tags: ms=<time to read the tags>
//   cover: too large                     (a picture was passed over)
//   cover: src=embedded|folder 32x32 crc32=<hex>   or   cover: none
//   cover: ms=<time to find and decode it>
// A failed read writes nothing and returns the error of aka_tags_read().
esp_err_t aka_tags_report(const char *path, FILE *out);
