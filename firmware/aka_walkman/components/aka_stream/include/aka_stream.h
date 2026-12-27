// Network audio over HTTP(S), Shoutcast and Icecast included, as byte sources
// for aka_player_play_src(). Used by the radio; also for DLNA, MPD and alarms.
// List aka_stream in PRIV_REQUIRES. Wi-Fi must be up (aka_wifi.h): hold it
// while a stream is open.
//
// The simple way, for one URL:
//
//   aka_src_t *src = NULL;
//   const char *hint = NULL;
//   esp_err_t err = aka_src_http_open(url, &src, &hint); // waits until ready
//   if (err == ESP_OK) {
//       err = aka_player_play_src(src, hint, &info);     // takes src over
//   }
//
// A stream (aka_stream_t) is the connection, its task and a buffer in PSRAM. It
// follows redirects and playlists (m3u, pls), takes chunked and ICY replies,
// and reconnects after a drop (1, 2, 4, then 8 s apart). A source is a view on
// it. A read of a source waits for data, a few seconds at the most; when the
// buffer stays empty, or fills far too slowly, the source ends (returns 0), so
// that the player never hangs. The
// stream then fills again, and a new source goes on where the old one stopped.
//
// Formats: MP3, AAC (ADTS), Ogg Vorbis and Opus, FLAC. MP3 and AAC start
// at a frame and give only whole frames; a chained Ogg stream ends the source
// at every link.
//
// Calls may come from any task but the player's. None of them may run in a
// task whose stack is smaller than 4 KB.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_src.h"
#include "esp_err.h"

#define AKA_STREAM_URL_MAX 256    // with the terminator
#define AKA_STREAM_TEXT_MAX 128   // of a title, with the terminator
#define AKA_STREAM_NAME_MAX 64    // of a station name, with the terminator
// Compressed data that is kept: over 5 s of FLAC, a minute of 128 kbit/s MP3.
#define AKA_STREAM_BUFFER_BYTES (1024 * 1024)

typedef struct aka_stream aka_stream_t;

typedef enum {
    AKA_STREAM_WAITING,  // connecting, or not enough buffered for a source
    AKA_STREAM_READY,    // a source can be taken
    AKA_STREAM_FINISHED, // a stream with an end, and all of it has been read
    AKA_STREAM_FAILED,   // it never started: see `error`
} aka_stream_state_t;

typedef enum {
    AKA_STREAM_NO_ERROR,
    AKA_STREAM_ERR_CONNECT,     // no such host, refused, silent
    AKA_STREAM_ERR_TLS,         // handshake or certificate
    AKA_STREAM_ERR_HTTP,        // an answer other than 200: see `http_status`
    AKA_STREAM_ERR_UNSUPPORTED, // not audio, or a format that is not listed above
    AKA_STREAM_ERR_NO_MEMORY,
} aka_stream_error_t;

typedef struct {
    aka_stream_state_t state;
    aka_stream_error_t error;
    int http_status;
    unsigned reconnects;  // tries since data last came
    size_t buffered;      // bytes waiting to be read
    const char *hint; // for aka_player_play_src(): "mp3", ...; "" if unknown
    uint16_t bitrate_kbps; // as the server says; 0 if it does not
    char name[AKA_STREAM_NAME_MAX];  // the server's name for itself, or empty
    char title[AKA_STREAM_TEXT_MAX]; // ICY StreamTitle at what is being read
} aka_stream_info_t;

// Starts to connect and returns at once. `url` is http:// or https://, without
// a user name. ESP_ERR_INVALID_ARG, ESP_ERR_NO_MEM.
esp_err_t aka_stream_open(const char *url, aka_stream_t **out);

// Until a source can be taken. ESP_ERR_TIMEOUT; else why it failed:
// ESP_ERR_NOT_SUPPORTED, ESP_ERR_NO_MEM, ESP_FAIL (aka_stream_info() says
// more).
esp_err_t aka_stream_wait(aka_stream_t *stream, uint32_t timeout_ms);

void aka_stream_info(aka_stream_t *stream, aka_stream_info_t *out);

// Called once, when a source is closed, in the task that closes it (the
// player's): it must not block or call the player. `ran_out`: the source had
// ended by itself; false means someone else took the player, or it was stopped.
typedef void (*aka_stream_closed_fn)(void *ctx, bool ran_out);

// A source over what is buffered; one at a time. It is not seekable and its
// size is unknown. ESP_ERR_INVALID_STATE while the one before is open,
// ESP_ERR_NO_MEM. `closed` may be NULL.
esp_err_t aka_stream_source(aka_stream_t *stream, aka_stream_closed_fn closed, void *ctx,
                            aka_src_t **out);

// Lets the stream go: an open source then reads 0 at once and stays safe to
// close. Returns without waiting; the connection and its task end by themselves
// within seconds. NULL is allowed.
void aka_stream_close(aka_stream_t *stream);

// Opens a stream, waits until it is ready and gives one source that closes the
// stream when it is closed. `hint` (NULL allowed) is set for
// aka_player_play_src(). Errors as for aka_stream_wait().
esp_err_t aka_src_http_open(const char *url, aka_src_t **out, const char **hint);

// "tls error", "unsupported", ...
const char *aka_stream_error_text(aka_stream_error_t error);
