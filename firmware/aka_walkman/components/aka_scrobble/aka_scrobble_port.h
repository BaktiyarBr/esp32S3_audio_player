// What the submitting code needs from where it runs. On the board:
// aka_scrobble_http.c and aka_scrobble_task.c; in the host tests: the test.
#pragma once

#include <stddef.h>

#include "esp_err.h"

#define AKA_SCROBBLE_TAG "scrobble"

typedef struct {
    const char *url;
    const char *content_type;
    const char *token; // ListenBrainz's, NULL for none
    const char *body;
    size_t length;
} aka_scrobble_request_t;

// A POST. ESP_OK: an answer came, its status in `*status` and as much of it as
// fits in `answer`, terminated. ESP_ERR_NO_MEM: not enough memory just now.
// Anything else: no answer.
esp_err_t aka_scrobble_port_post(const aka_scrobble_request_t *request, int *status, char *answer,
                                 size_t size);

// Around everything that touches the queue file.
void aka_scrobble_port_lock(void);
void aka_scrobble_port_unlock(void);

// PSRAM on the board. Zeroed.
void *aka_scrobble_port_alloc(size_t bytes);
void aka_scrobble_port_free(void *memory);
