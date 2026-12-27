// The library: a page of artists, albums or tracks. Plain C, tested on the host.
#pragma once

#include "aka_mpd_conn.h"

// The command that lists `query`, without paging for artists and albums (the
// server cannot page those), with a window of one entry more than a page for
// tracks. false: a name that the protocol cannot carry.
bool aka_mpd_list_command(const aka_mpd_query_t *query, char *out, size_t size);

// The command that adds what AKA_MPD_TRACKS lists to the queue.
bool aka_mpd_findadd_command(const aka_mpd_query_t *query, char *out, size_t size);

// Reads the page of `query` into `page`.
aka_mpd_result_t aka_mpd_list(aka_mpd_conn_t *conn, const aka_mpd_query_t *query,
                              aka_mpd_page_t *page);
