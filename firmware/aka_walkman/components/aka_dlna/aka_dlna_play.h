// What the player task does for the renderer: opens the address, gives it to
// the player, pauses, seeks and lets go. Its calls may block for seconds. One
// task owns the struct. Plain C, tested on the host with fakes for the player
// and the stream.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_dlna_service.h"
#include "aka_session.h"
#include "aka_stream.h"

#define AKA_DLNA_SOURCE "DLNA" // the session's source name
#define AKA_DLNA_HINT_MAX 64
#define AKA_DLNA_OPEN_MS 10000 // to be ready to play, at the most
// What one call of the player may take, at the most: to open, and to seek. A
// seek in a long MP3 or AAC file reads all of it up to the place, so it gets
// longer. A Stop or another song from the app ends either at once; the player's
// own buttons wait for it, which is why it is not longer still.
#define AKA_DLNA_CALL_MS 30000
#define AKA_DLNA_SEEK_MS 60000
// Read into memory to be seeked in, when the server gives no parts of a file.
#define AKA_DLNA_COPY_MAX (8u * 1024 * 1024)

typedef struct {
    void *ctx;
    void (*opened)(void *ctx, unsigned play_id, int code, uint32_t duration_ms);
    void (*sought)(void *ctx, unsigned play_id, int code);
    void (*closed)(void *ctx, unsigned play_id); // the music is over
    // A newer job waits, or the task is to end: what takes long is given up.
    bool (*overtaken)(void *ctx, unsigned play_id);
    void (*toast)(void *ctx, const char *text);
    // Called by the player task when it closes a source: must only queue it, for
    // aka_dlna_play_let_go() in the owning task.
    void (*let_go)(void *ctx, unsigned serial, bool ran_out);
    uint32_t (*now_ms)(void);
} aka_dlna_play_ports_t;

typedef struct {
    aka_dlna_play_ports_t ports;
    aka_stream_t *stream; // of ticket 041; NULL with a ranged source
    bool loaded;          // the player has our source
    bool seekable;        // and it can be seeked in
    unsigned serial;      // of that source: what is said of another is ignored
    unsigned issued;      // the last serial that a source was given
    aka_dlna_job_t job;   // the last one that opened
    char hint[AKA_DLNA_HINT_MAX];
    aka_session_info_t info; // what the display gets
    aka_session_info_t now;  // room to ask the session (too large for a stack)
} aka_dlna_play_t;

// One at a time: the sources' callbacks find it.
void aka_dlna_play_init(aka_dlna_play_t *play, const aka_dlna_play_ports_t *ports);
void aka_dlna_play_job(aka_dlna_play_t *play, const aka_dlna_job_t *job);
// A source was closed; to be taken in before the next job.
void aka_dlna_play_let_go(aka_dlna_play_t *play, unsigned serial, bool ran_out);
// Stops the music if it is ours, and closes everything.
void aka_dlna_play_end(aka_dlna_play_t *play);
