// A remote M3U or PLS playlist: its first stream. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "aka_stream_url.h"

#define AKA_PLAYLIST_BYTES_MAX 4096 // what is read of one

// Whether a reply of this type, from this address, is a playlist.
bool aka_playlist_is(const char *content_type, const aka_url_t *url);

// The first entry of `text`, resolved against `base`. false: there is none, or
// it is an HLS playlist, which is not supported.
bool aka_playlist_first(const char *text, const char *base, char *url, size_t size);
