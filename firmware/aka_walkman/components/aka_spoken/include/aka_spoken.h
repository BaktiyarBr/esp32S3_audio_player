// Spoken mode: podcasts and audiobooks. Files under /sdcard/Podcasts and
// /sdcard/Audiobooks, and in folders with a file called ".spoken", resume where
// they were left, can play faster or slower at the same pitch and have chapters.
// A component that uses this lists aka_spoken in its PRIV_REQUIRES.
//
// Every function may be called from any task except the player's (the
// transform). Those that move or change playback wait for the player.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_queue.h"
#include "esp_err.h"

#define AKA_SPOKEN_SKIP_BACK_S 15
#define AKA_SPOKEN_SKIP_FORWARD_S 30
#define AKA_SPOKEN_NAME_BYTES 48
#define AKA_SPOKEN_PATH_BYTES AKA_QUEUE_PATH_MAX
#define AKA_SPOKEN_ITEMS_MAX 200
#define AKA_SPOKEN_CELLS 6 // of a progress bar

typedef struct {
    char name[AKA_SPOKEN_NAME_BYTES]; // the file name without its extension
    char path[AKA_SPOKEN_PATH_BYTES];
    bool is_new;   // nothing is remembered for it
    uint8_t cells; // filled ones, 0..AKA_SPOKEN_CELLS
} aka_spoken_item_t;

typedef struct {
    uint32_t start_ms; // in the file
    char title[AKA_SPOKEN_NAME_BYTES];
} aka_spoken_chapter_t;

// ---------------- the list of spoken files ----------------

// Reads the card again, in the background; the list changes as it is found.
void aka_spoken_scan(void);
bool aka_spoken_scanning(void);
size_t aka_spoken_items(void);
bool aka_spoken_item(size_t index, aka_spoken_item_t *out);
// Plays the file of the item; the queue stays as it is.
esp_err_t aka_spoken_play(size_t index);
// "[###---]" for a remembered file, "new" for another; `size` 9 is enough.
void aka_spoken_bar(const aka_spoken_item_t *item, char *out, size_t size);

// ---------------- what plays ----------------

// Whether a spoken file is loaded, playing or paused.
bool aka_spoken_active(void);

// 0.75, 1.0, 1.25, 1.5, 1.75 or 2.0; it applies to spoken files.
// ESP_ERR_INVALID_ARG for another value. ESP_ERR_NOT_SUPPORTED, "unavailable":
// the file that is loaded has a rate above 48 kHz; the setting stays as it was.
esp_err_t aka_spoken_set_speed(float speed);
float aka_spoken_speed(void);
// The next setting, round and round.
float aka_spoken_next_speed(void);
bool aka_spoken_speed_available(void);
// Share of one core that the stretcher takes; 0 while it is idle.
unsigned aka_spoken_cpu_pct(void);

// ESP_ERR_INVALID_STATE: nothing is loaded.
esp_err_t aka_spoken_skip(int seconds);

// The chapters of the loaded file.
size_t aka_spoken_chapters(void);
bool aka_spoken_chapter_get(size_t index, aka_spoken_chapter_t *out);
// The one that is heard, -1 before the first or without chapters.
int aka_spoken_chapter_now(void);
esp_err_t aka_spoken_chapter_go(size_t index);
// To the next (+1) or previous (-1) chapter; without chapters it skips 30 s
// forward or 15 s back.
esp_err_t aka_spoken_chapter_step(int step);

// `fn` is called when the list, the chapters or the current chapter change, from
// any task; NULL removes it.
void aka_spoken_on_change(void (*fn)(void));
