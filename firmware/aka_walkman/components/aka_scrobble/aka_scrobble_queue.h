// The queue file: one line per play, oldest first. Plain C, tested on the host.
// Not safe for two tasks at once: the caller holds a lock.
//
// Appending and dropping the oldest may happen while a submission is under way,
// so a line is known by a number that a drop does not change: how many lines
// have been dropped from the front, plus where it is now.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_scrobble_entry.h"
#include "esp_err.h"

#define AKA_SCROBBLE_QUEUE_MAX 5000
#define AKA_SCROBBLE_PATH_BYTES 64
#define AKA_SCROBBLE_WORK_BYTES (2 * AKA_SCROBBLE_LINE_BYTES)

typedef struct {
    char path[AKA_SCROBBLE_PATH_BYTES];
    char spare[AKA_SCROBBLE_PATH_BYTES]; // the new file, while it is written
    char *work;                          // AKA_SCROBBLE_WORK_BYTES
    uint32_t count;                      // lines in the file, once loaded
    uint32_t dropped;
    uint32_t generation; // changes when the file may be another one
    bool loaded;
    bool torn; // the last line has no newline
} aka_scrobble_queue_t;

typedef enum {
    AKA_SCROBBLE_KEEP,
    AKA_SCROBBLE_CHANGE, // the entry was altered: write it anew
    AKA_SCROBBLE_DROP,
} aka_scrobble_edit_t;

typedef aka_scrobble_edit_t (*aka_scrobble_edit_fn)(void *ctx, uint32_t number,
                                                    aka_scrobble_entry_t *entry);
// False: no further.
typedef bool (*aka_scrobble_visit_fn)(void *ctx, uint32_t number,
                                      const aka_scrobble_entry_t *entry);

// `work` stays with the queue.
void aka_scrobble_queue_init(aka_scrobble_queue_t *queue, const char *path, char *work);
// Counts the lines and finishes a rewrite that was cut off. Does nothing if that
// was done; every other call does it first. ESP_FAIL: no card, or read error.
esp_err_t aka_scrobble_queue_load(aka_scrobble_queue_t *queue);
// The card was taken out or put in: read anew.
void aka_scrobble_queue_forget(aka_scrobble_queue_t *queue);

esp_err_t aka_scrobble_queue_append(aka_scrobble_queue_t *queue,
                                    const aka_scrobble_entry_t *entry);
// Drops the oldest lines beyond `max`; `*gone` says how many.
esp_err_t aka_scrobble_queue_trim(aka_scrobble_queue_t *queue, uint32_t max, uint32_t *gone);
// The entries from number `from` on. Lines that are not entries are passed over.
esp_err_t aka_scrobble_queue_read(aka_scrobble_queue_t *queue, uint32_t from,
                                  aka_scrobble_visit_fn visit, void *ctx);
// Writes the file anew as `edit` says. Lines that are not entries are dropped.
// The old file stays if anything fails.
esp_err_t aka_scrobble_queue_rewrite(aka_scrobble_queue_t *queue, aka_scrobble_edit_fn edit,
                                     void *ctx);
