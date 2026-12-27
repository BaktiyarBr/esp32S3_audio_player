// Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_mpd_list.h"

#define WINDOW_BYTES 32

typedef struct {
    aka_mpd_page_t *page;
    const char *tag; // that starts an entry: "Artist", "Album" or "file"
    bool tracks;
    bool titled;      // the current track has its title
    unsigned seen;    // entries of the reply so far
    aka_mpd_entry_t *current; // NULL: the entry is outside the page
} reading_t;

// The window of one entry more than a page tells whether there is a next one.
static void window_text(char *out, size_t size, unsigned offset)
{
    snprintf(out, size, "window %u:%u", offset, offset + AKA_MPD_PAGE + 1);
}

bool aka_mpd_list_command(const aka_mpd_query_t *query, char *out, size_t size)
{
    char window[WINDOW_BYTES];
    window_text(window, sizeof(window), query->offset);
    switch (query->kind) {
    case AKA_MPD_ARTISTS:
        return aka_mpd_command(out, size, "list artist", NULL, 0, NULL);
    case AKA_MPD_ALBUMS: {
        const char *args[] = {query->artist};
        return query->any_artist ? aka_mpd_command(out, size, "list album", NULL, 0, NULL)
                                 : aka_mpd_command(out, size, "list album artist", args, 1, NULL);
    }
    case AKA_MPD_TRACKS: {
        // "find artist "A" album "B"": the second tag name goes between.
        const char *args[] = {query->artist};
        const char *album[] = {query->album};
        char tail[AKA_MPD_COMMAND_BYTES];
        if (!aka_mpd_command(tail, sizeof(tail), "album", album, 1, window)) {
            return false;
        }
        tail[strlen(tail) - 1] = '\0'; // its line break
        return aka_mpd_command(out, size, "find artist", args, 1, tail);
    }
    case AKA_MPD_SEARCH: {
        const char *args[] = {query->search};
        return aka_mpd_command(out, size, "search any", args, 1, window);
    }
    }
    return false;
}

bool aka_mpd_findadd_command(const aka_mpd_query_t *query, char *out, size_t size)
{
    const char *args[] = {query->artist};
    const char *album[] = {query->album};
    char tail[AKA_MPD_COMMAND_BYTES];
    if (!aka_mpd_command(tail, sizeof(tail), "album", album, 1, NULL)) {
        return false;
    }
    tail[strlen(tail) - 1] = '\0';
    return aka_mpd_command(out, size, "findadd artist", args, 1, tail);
}

static void start_entry(reading_t *reading, const char *value)
{
    aka_mpd_page_t *page = reading->page;
    const unsigned at = reading->seen++;
    reading->current = NULL;
    reading->titled = false;
    // A track reply starts at the offset already; the others hold everything.
    const unsigned first = reading->tracks ? 0 : page->offset;
    if (at < first || page->count >= AKA_MPD_PAGE) {
        return;
    }
    reading->current = &page->entries[page->count++];
    *reading->current = (aka_mpd_entry_t){0};
    if (reading->tracks) {
        // A path too long to keep cannot be played: it gets none.
        if (strlen(value) < sizeof(reading->current->uri)) {
            aka_mpd_copy(reading->current->uri, sizeof(reading->current->uri), value);
        }
        value = aka_mpd_basename(value);
    }
    aka_mpd_copy(reading->current->name, sizeof(reading->current->name), value);
}

static void read_pair(void *ctx, const char *key, const char *value)
{
    reading_t *reading = ctx;
    if (strcmp(key, reading->tag) == 0) {
        start_entry(reading, value);
    } else if (reading->tracks && reading->current != NULL && !reading->titled
               && strcmp(key, "Title") == 0 && value[0] != '\0') {
        aka_mpd_copy(reading->current->name, sizeof(reading->current->name), value);
        reading->titled = true;
    }
}

aka_mpd_result_t aka_mpd_list(aka_mpd_conn_t *conn, const aka_mpd_query_t *query,
                              aka_mpd_page_t *page)
{
    page->offset = query->offset;
    page->count = 0;
    page->total = 0;
    page->more = false;
    char command[AKA_MPD_COMMAND_BYTES];
    if (!aka_mpd_list_command(query, command, sizeof(command))) {
        snprintf(conn->error, sizeof(conn->error), "name not usable");
        return AKA_MPD_ACK;
    }
    const bool tracks = query->kind == AKA_MPD_TRACKS || query->kind == AKA_MPD_SEARCH;
    reading_t reading = {
        .page = page,
        .tracks = tracks,
        .tag = tracks                             ? "file"
               : query->kind == AKA_MPD_ARTISTS ? "Artist"
                                                : "Album",
    };
    const aka_mpd_result_t result = aka_mpd_conn_run(conn, command, read_pair, &reading);
    if (result == AKA_MPD_OK) {
        const unsigned past = tracks ? AKA_MPD_PAGE : query->offset + AKA_MPD_PAGE;
        page->more = reading.seen > past;
        page->total = tracks ? 0 : reading.seen;
    }
    return result;
}
