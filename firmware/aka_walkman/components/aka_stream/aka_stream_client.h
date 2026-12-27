// Asks for a URL and follows redirects and playlists to the stream. Plain C,
// tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_stream_http.h"
#include "aka_stream_port.h"

#define AKA_CLIENT_HOPS_MAX 5 // redirects and playlists in all

typedef struct {
    aka_net_t *net; // open, the head of its reply read
    aka_http_head_t head;
    size_t body_len; // of the body, this much is at the start of `work`
    // Room for the request, the head or a playlist.
    uint8_t work[AKA_HTTP_HEAD_MAX + 1];
} aka_client_t;

// `from`: the byte to start at, 0 for the whole. `stop` is asked between waits;
// when it says so the connection is given up. On success `url` becomes the
// address of the stream; else `status` holds the server's, if it was that.
aka_stream_error_t aka_client_open(aka_client_t *client, char url[AKA_STREAM_URL_MAX],
                                   uint64_t from, bool (*stop)(void *ctx), void *ctx,
                                   int *status);
