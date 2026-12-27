// The receiver's connections on the board: TCP to the access point, HTTPS with
// the certificate checked, and ranged downloads of an audio file over one kept
// connection. Every wait has an end.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_sp_core.h"
#include "esp_err.h"

// From now on nothing new is started and waits end early (or again, with false).
void aka_sp_net_quit(bool quitting);
bool aka_sp_net_quitting(void);

// One connection at a time, to "host:port".
bool aka_sp_net_connect(const char *address, aka_sp_io_t *io);
void aka_sp_net_disconnect(void);

bool aka_sp_net_https(const aka_sp_https_t *request, int *status, uint8_t *out, size_t size,
                      size_t *len);

typedef struct aka_sp_range aka_sp_range_t;

// `url` is copied. NULL without memory, or if it is not https.
aka_sp_range_t *aka_sp_range_open(const char *url);
// As aka_sp_audio_io_t's fetch.
esp_err_t aka_sp_range_get(aka_sp_range_t *range, uint64_t offset, uint8_t *out, size_t len,
                           size_t *got, uint64_t *total);
void aka_sp_range_close(aka_sp_range_t *range);
