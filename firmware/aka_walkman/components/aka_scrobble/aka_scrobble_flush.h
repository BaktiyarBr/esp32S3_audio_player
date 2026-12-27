// Sends the queue: batches, what each answer means for them, the back-off after a
// failure, and the times of plays that were recorded before the clock was set.
// Plain C, tested on the host. Takes the port's lock around the file, never
// around a request.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_scrobble_api.h"
#include "aka_scrobble_queue.h"

// Batches in one pass before the file is rewritten without what was accepted.
#define AKA_SCROBBLE_PASS_BATCHES 10

typedef struct {
    unsigned failures; // in a row
    int64_t retry_at_ms;
} aka_scrobble_backoff_t;

typedef struct {
    aka_scrobble_backoff_t service[AKA_SCROBBLE_SERVICES];
} aka_scrobble_state_t;

typedef struct {
    int64_t now_ms;   // since the player started
    int64_t unix_now; // 0: the clock is not set
    uint32_t up_s;
    uint32_t boot;
} aka_scrobble_clock_t;

// Masks of services.
typedef struct {
    unsigned failed; // could not be reached or would not take them
    unsigned more;   // the pass ended with entries still to send to them
} aka_scrobble_outcome_t;

// The next try of `service` is 1, 5, then every 30 minutes away.
void aka_scrobble_fail(aka_scrobble_state_t *state, unsigned service, int64_t now_ms);
// Which of `services` are not waiting after a failure.
unsigned aka_scrobble_ready(const aka_scrobble_state_t *state, unsigned services,
                            int64_t now_ms);
// Whether the wait of one of `services` that failed is over.
bool aka_scrobble_retry_due(const aka_scrobble_state_t *state, unsigned services,
                            int64_t now_ms);
// The waits are over, or the tokens are new.
void aka_scrobble_forgive(aka_scrobble_state_t *state, unsigned services);

// Gives an entry without a time one, if the clock is set. True if it changed.
bool aka_scrobble_stamp(aka_scrobble_entry_t *entry, const aka_scrobble_clock_t *clock);
// The same for the whole queue; the file is rewritten only if needed.
esp_err_t aka_scrobble_stamp_queue(aka_scrobble_queue_t *queue,
                                   const aka_scrobble_clock_t *clock);

// One pass over the queue for each of `services` (of those configured), then
// removes what every configured service is through with. `clock->now_ms` is read
// once: a failure counts from there.
aka_scrobble_outcome_t aka_scrobble_flush(aka_scrobble_queue_t *queue,
                                          const aka_scrobble_config_t *config,
                                          aka_scrobble_state_t *state, unsigned services,
                                          const aka_scrobble_clock_t *clock);

// Tells the configured services what plays now. Nothing is kept or repeated.
void aka_scrobble_now_playing(const aka_scrobble_config_t *config,
                              const aka_scrobble_entry_t *entry);
