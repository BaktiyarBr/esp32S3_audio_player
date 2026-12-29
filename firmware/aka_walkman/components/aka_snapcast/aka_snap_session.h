// A Snapcast client without its socket: takes the server's messages, plays the
// stream, keeps the volume and says what to send. Plain C, tested on the host;
// every call comes from one task.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_session.h"
#include "aka_snap_clock.h"
#include "aka_snap_decode.h"
#include "aka_snap_play.h"
#include "aka_snap_proto.h"
#include "aka_snap_volume.h"

#define AKA_SNAP_TAG "snapcast"
#define AKA_SNAP_NAME_MAX 64   // of a stream, with the terminator
#define AKA_SNAP_TICK_MS 20    // tick() this often, or more
#define AKA_SNAP_MAC_TEXT 18   // "xx:xx:xx:xx:xx:xx" and the terminator

typedef struct {
    esp_err_t (*send)(void *ctx, const uint8_t *data, size_t len);
    int (*volume)(void *ctx); // the player's, 0..100
    void (*set_volume)(void *ctx, int volume);
    // Something to tell the user on the display.
    void (*notice)(void *ctx, const char *text);
    // What the screen shows has changed: see aka_snap_session_status().
    void (*changed)(void *ctx);
    // A new stream began: its name may have changed.
    void (*new_stream)(void *ctx);
    void *ctx;
} aka_snap_host_t;

typedef struct {
    aka_session_state_t state;
    char name[AKA_SNAP_NAME_MAX];        // of the stream, "" if not known
    char format[AKA_SESSION_FORMAT_MAX]; // e.g. "FLAC 48/16", "" without a stream
} aka_snap_status_t;

typedef struct {
    aka_snap_host_t host;
    aka_snap_out_t out;
    aka_snap_clock_t clock;
    aka_snap_volume_t volume;
    aka_snap_settings_t settings;
    bool have_settings;
    bool local_mute; // play/pause on the player; kept over a reconnect
    bool busy;       // the output belongs to somebody else
    aka_snap_decoder_t *decoder;
    aka_snap_format_t format;
    char codec[16];
    char name[AKA_SNAP_NAME_MAX];
    int64_t chunk_us; // our clock: the target of the chunk in hand
    int64_t time_due_us;
    int64_t tick_due_us; // of the volume
    int64_t stats_due_us;
    int64_t retry_us; // the output failed: not before this
    unsigned quick_syncs;
    uint16_t time_id;
    bool out_failed;
    bool far_ahead; // said that a chunk was
    aka_snap_status_t status;
    aka_snap_play_t play;
} aka_snap_session_t;

// Once, when the mode starts.
void aka_snap_session_init(aka_snap_session_t *session, const aka_snap_out_t *out,
                           const aka_snap_host_t *host);
// The socket is open: says hello. `mac` is this player's and is not logged.
esp_err_t aka_snap_session_connected(aka_snap_session_t *session, const char *mac,
                                     const char *version);
// One message, received at `received_us` of our clock. An error: the stream is
// broken and the connection is to be closed.
esp_err_t aka_snap_session_message(aka_snap_session_t *session, const aka_snap_header_t *header,
                                   const uint8_t *payload, int64_t received_us);
void aka_snap_session_tick(aka_snap_session_t *session);
// From the output's tap, see aka_snap_play_measure().
void aka_snap_session_measure(aka_snap_session_t *session, int64_t at_us, uint64_t before,
                              size_t n);
// The connection is gone, or the mode ends: silence, and forget the stream.
void aka_snap_session_disconnected(aka_snap_session_t *session);
// Play/pause on the player: mutes and unmutes here, the server goes on.
void aka_snap_session_toggle(aka_snap_session_t *session);
// The name of the stream, once it is known.
void aka_snap_session_name(aka_snap_session_t *session, const char *name);
const aka_snap_status_t *aka_snap_session_status(const aka_snap_session_t *session);
// Whether the output is this session's, the silence before a stream included.
bool aka_snap_session_holds_output(const aka_snap_session_t *session);
// Whether sound of this session is on the output.
bool aka_snap_session_audible(const aka_snap_session_t *session);
// The player's volume to go back to now that the mode ends, or -1.
int aka_snap_session_leave_volume(const aka_snap_session_t *session);

// The stream of the client with id `mac` in the answer to the control port's
// "Server.GetStatus". False if it is not in it.
bool aka_snap_find_stream(const char *json, size_t len, const char *mac, char *name, size_t size);
