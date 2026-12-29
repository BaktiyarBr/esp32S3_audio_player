// Client of a Music Player Daemon on the home network. It is the mode
// "netclient:mpd" (aka_mode.h): it browses the server's library, controls its
// queue and plays its HTTP stream output (setting `mpd_stream`) through
// aka_stream. What MPD plays is heard here only after this player or another
// MPD client has asked for it: connecting alone makes no sound. MPD's volume
// is never applied to the player.
//
// Every call may come from any task with a stack of 4 KB or more; none waits for
// the server. What goes wrong is logged (tag "mpd") and, where a user asked,
// shown on the display.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define AKA_MPD_MODE "netclient:mpd"
#define AKA_MPD_PAGE 50         // entries of one page
#define AKA_MPD_NAME_BYTES 256  // of a name, with the terminator
#define AKA_MPD_URI_BYTES 384   // of a track's path, with the terminator
#define AKA_MPD_TAG_BYTES 128   // of a title, artist or album of the song

typedef enum {
    AKA_MPD_STOPPED,
    AKA_MPD_PLAYING,
    AKA_MPD_PAUSED,
} aka_mpd_state_t;

typedef struct {
    aka_mpd_state_t state;
    int song_pos; // in the queue, -1 if none
    int song_id;  // likewise
    uint32_t elapsed_ms;
    uint32_t duration_ms; // 0 if unknown
    int volume;           // the server's, -1 if it has none
    unsigned queue_length;
} aka_mpd_status_t;

typedef struct {
    char title[AKA_MPD_TAG_BYTES];
    char artist[AKA_MPD_TAG_BYTES];
    char album[AKA_MPD_TAG_BYTES];
    char file[AKA_MPD_URI_BYTES];
    uint32_t duration_ms;
} aka_mpd_song_t;

typedef enum {
    AKA_MPD_ARTISTS,
    AKA_MPD_ALBUMS, // of `artist`, or all with `any_artist`
    AKA_MPD_TRACKS, // of `album` by `artist`
    AKA_MPD_SEARCH, // tracks with `search` in a tag or the path
} aka_mpd_kind_t;

typedef struct {
    aka_mpd_kind_t kind;
    bool any_artist;
    unsigned offset; // of the page's first entry
    char artist[AKA_MPD_NAME_BYTES];
    char album[AKA_MPD_NAME_BYTES];
    char search[AKA_MPD_NAME_BYTES];
} aka_mpd_query_t;

typedef struct {
    // The artist or album as the server has it (empty for untagged files), or a
    // track's title, else its file name.
    char name[AKA_MPD_NAME_BYTES];
    char uri[AKA_MPD_URI_BYTES]; // of a track; empty for the others
} aka_mpd_entry_t;

typedef struct {
    aka_mpd_entry_t entries[AKA_MPD_PAGE];
    unsigned offset;
    unsigned count;
    unsigned total; // of the whole list; 0 if the server does not say
    bool more;      // there is a page after this one
} aka_mpd_page_t;

// Switches to the mode if another one is on, and connects again if the
// connection was let go for another source. ESP_ERR_NOT_FOUND: no such mode.
esp_err_t aka_mpd_open(void);
bool aka_mpd_connected(void);

// Asks for the page of `query`; `ticket` names the request. Only the last one
// asked for is answered. Switches to the mode if needed, and wakes a connection
// that was let go for another source. ESP_ERR_NO_MEM, ESP_ERR_TIMEOUT: could
// not ask.
esp_err_t aka_mpd_browse(const aka_mpd_query_t *query, uint32_t *ticket);
// ESP_ERR_TIMEOUT: not there yet. ESP_ERR_NOT_FOUND: another request has
// taken its place. ESP_FAIL: the server did not give it. ESP_OK: copied to
// `page`.
esp_err_t aka_mpd_page(uint32_t ticket, aka_mpd_page_t *page);

// The ones below switch to the mode if needed and only ask. ESP_ERR_NO_MEM,
// ESP_ERR_TIMEOUT: could not ask.
esp_err_t aka_mpd_play(void); // goes on, or starts the queue
esp_err_t aka_mpd_play_pos(unsigned pos);
esp_err_t aka_mpd_play_id(int id);
esp_err_t aka_mpd_pause(void);
esp_err_t aka_mpd_stop(void);
esp_err_t aka_mpd_next(void);
esp_err_t aka_mpd_prev(void);
esp_err_t aka_mpd_seek(uint32_t ms);
esp_err_t aka_mpd_clear(void);
esp_err_t aka_mpd_add(const char *uri); // ESP_ERR_INVALID_ARG: too long
// Replaces the queue with the tracks of `query` (AKA_MPD_TRACKS) and plays the
// one at `index` of the whole list.
esp_err_t aka_mpd_play_album(const aka_mpd_query_t *query, unsigned index);
// Replaces the queue with one track and plays it.
esp_err_t aka_mpd_play_uri(const char *uri);
