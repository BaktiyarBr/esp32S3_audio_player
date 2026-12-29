// http and https URLs. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_stream.h"

#define AKA_STREAM_HOST_MAX 128 // with the terminator

typedef struct {
    bool tls;
    uint16_t port;
    char host[AKA_STREAM_HOST_MAX];
    char path[AKA_STREAM_URL_MAX]; // from the '/', the query included
} aka_url_t;

// false: not http(s), a user name, a space or control character, or too long.
bool aka_url_parse(const char *text, aka_url_t *out);

// The address a Location header or a playlist entry means, seen from `base`.
// false: it is none, or too long.
bool aka_url_resolve(const char *base, const char *reference, char *out, size_t size);

// Whether the path (before any query) ends in ".<extension>", any case.
bool aka_url_has_extension(const aka_url_t *url, const char *extension);
