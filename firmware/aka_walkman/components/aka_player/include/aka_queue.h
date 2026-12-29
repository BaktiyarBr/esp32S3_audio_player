// The play queue: what is in it, in which order it plays, shuffle and repeat.
// Every call may come from any task. Entries are copied in and out.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define AKA_QUEUE_PATH_MAX 512 // with the terminator; as long as the library indexes
#define AKA_QUEUE_MAX 5000

typedef struct {
    char path[AKA_QUEUE_PATH_MAX]; // the audio file
    uint16_t cue_track;            // CUE TRACK number, 0 for a whole file
    uint32_t start_ms;             // where the entry starts in the file
    uint32_t end_ms;               // where it ends, 0: at the end of the file
} aka_queue_entry_t;

typedef enum {
    AKA_REPEAT_OFF,
    AKA_REPEAT_ONE,
    AKA_REPEAT_ALL,
} aka_repeat_t;

size_t aka_queue_length(void);
// ESP_ERR_NOT_FOUND past the end.
esp_err_t aka_queue_get(size_t index, aka_queue_entry_t *out);
// ESP_ERR_NO_MEM if there is no room.
esp_err_t aka_queue_append(const aka_queue_entry_t *entry);
// Behind the current entry, in the list and in the order of play.
esp_err_t aka_queue_insert_next(const aka_queue_entry_t *entry);
// ESP_ERR_NOT_FOUND past the end. A track that is playing goes on.
esp_err_t aka_queue_remove(size_t index);
void aka_queue_clear(void);

// Index of the current entry, or -1.
int aka_queue_current(void);

// Turning shuffle on puts the current entry first and the others behind it in
// the order that `seed` gives; every entry plays once per round.
void aka_queue_set_shuffle(bool on, uint32_t seed);
bool aka_queue_shuffle(void);
void aka_queue_set_repeat(aka_repeat_t repeat);
aka_repeat_t aka_queue_repeat(void);

// The entry as text: the path, or "<path>#<n>" for a CUE track.
void aka_queue_label(const aka_queue_entry_t *entry, char *out, size_t size);
