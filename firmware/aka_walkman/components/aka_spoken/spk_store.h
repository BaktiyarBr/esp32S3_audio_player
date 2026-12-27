// The remembered positions, <root>/.aka/positions.db, keyed by path and file
// size. One text line per file, the newest last:
//   <size> TAB <position_ms> TAB <duration_ms> TAB <finished> TAB <path>
// The file is written anew beside the old one and then takes its place, so a
// power cut leaves one of the two. Plain C, tested on the host. The caller
// lets only one task in at a time.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#define SPK_STORE_MAX 500        // files remembered; the oldest are forgotten
#define SPK_RESUME_REWIND_MS 5000
#define SPK_FINISHED_MS 30000    // this close to the end counts as finished

typedef struct {
    uint64_t size; // of the file, bytes
    uint32_t position_ms;
    uint32_t duration_ms; // 0 if unknown
    bool finished;
} spk_pos_t;

// What is stored for a position: finished from 30 s before the end on.
spk_pos_t spk_pos_make(uint64_t size, uint32_t position_ms, uint32_t duration_ms);
// Where to go on: 5 s before the position, the start for a finished file.
uint32_t spk_pos_resume_ms(const spk_pos_t *pos);

// ESP_ERR_NOT_FOUND: nothing for this path, or the file has another size now.
esp_err_t spk_store_get(const char *root, const char *path, uint64_t size, spk_pos_t *out);
// ESP_ERR_INVALID_ARG, ESP_ERR_NO_MEM, ESP_FAIL (the old file is kept).
esp_err_t spk_store_put(const char *root, const char *path, const spk_pos_t *pos);

typedef void (*spk_store_each_fn)(void *ctx, const char *path, const spk_pos_t *pos);
// Every entry. A missing file has none.
esp_err_t spk_store_each(const char *root, spk_store_each_fn fn, void *ctx);
