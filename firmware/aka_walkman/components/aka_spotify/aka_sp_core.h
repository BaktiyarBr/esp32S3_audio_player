// The Spotify Connect receiver behind the network interface: login to an access
// point, the remote control, the queue, fetching what a track needs and telling
// the app and the screens what plays. One task calls it; everything it does to
// the outside goes through aka_sp_port_t. Plain C, tested on the host against a
// stand-in server.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_session.h"
#include "aka_sp_ap.h"
#include "aka_sp_audio.h"
#include "aka_sp_blob.h"
#include "aka_sp_cover.h"
#include "aka_sp_meta.h"

#define AKA_SP_SOURCE "spotify"

typedef struct {
    bool post;          // else GET
    const char *url;    // https only
    const char *bearer; // NULL: none
    const char *body;   // of a POST, a form
} aka_sp_https_t;

typedef enum {
    AKA_SP_PLAY_OK,
    AKA_SP_PLAY_REFUSED, // the file does not decrypt: the key is of no use
    AKA_SP_PLAY_FAILED,
    AKA_SP_PLAY_BLOCKED, // Bluetooth is on: there is no memory for both
    AKA_SP_PLAY_TAKEN,   // not started: the user has picked something else
} aka_sp_play_result_t;

// Asked by play() right before the player gets the track, however long its
// start took, and right after. false: the user has a file there, which is to be
// left alone.
typedef bool (*aka_sp_may_start_fn)(void *arg);

typedef struct {
    void *ctx;
    uint32_t (*now_ms)(void *ctx);
    int64_t (*unix_ms)(void *ctx);
    // The connection to an access point, "host:port".
    bool (*connect)(void *ctx, const char *host, aka_sp_io_t *io);
    void (*disconnect)(void *ctx);
    // One request with the certificate checked. false if it got no answer or the
    // answer does not fit.
    bool (*https)(void *ctx, const aka_sp_https_t *request, int *status, uint8_t *out,
                  size_t size, size_t *len);
    // Starts the file at `position_ms`.
    aka_sp_play_result_t (*play)(void *ctx, const char *url,
                                 const uint8_t key[AKA_SP_KEY_BYTES],
                                 const aka_session_info_t *info, uint32_t position_ms,
                                 aka_sp_may_start_fn may_start, void *arg);
    // Stops a file of the player's own, if it has one: the app wants the sound.
    void (*hush)(void *ctx);
    // Whether the player has a file of its own loaded, paused or not.
    bool (*local_file)(void *ctx);
    bool (*pause)(void *ctx, bool pause);
    bool (*seek)(void *ctx, uint32_t ms);
    // Lets go of what play() started; its end is then not reported.
    void (*stop)(void *ctx);
    uint32_t (*position_ms)(void *ctx);
    // What the screens show; NULL: nothing is shown any more.
    void (*publish)(void *ctx, const aka_session_info_t *info);
    void (*toast)(void *ctx, const char *text);
    // The credentials to keep; NULL: forget them.
    void (*save)(void *ctx, const aka_sp_creds_t *creds);
    // The user's own developer application; false without one.
    bool (*app_key)(void *ctx, char *id, size_t id_size, char *secret, size_t secret_size);
    int (*volume)(void *ctx); // 0..100
    void (*set_volume)(void *ctx, int level);
    // A JPEG as the display's picture; false if it cannot be read.
    bool (*cover)(void *ctx, const uint8_t *jpeg, size_t len, uint8_t bits[AKA_SP_COVER_BYTES]);
} aka_sp_port_t;

// What happens on the player's side: keys, and what became of play().
typedef enum {
    AKA_SP_EVENT_PLAY_PAUSE,
    AKA_SP_EVENT_NEXT,
    AKA_SP_EVENT_PREV,
    AKA_SP_EVENT_SEEK,   // value: milliseconds
    AKA_SP_EVENT_PAUSED, // the player was paused or resumed by someone else
    AKA_SP_EVENT_RESUMED,
    AKA_SP_EVENT_ENDED,   // the track was heard to its end
    AKA_SP_EVENT_STARVED, // it stopped for want of data
    AKA_SP_EVENT_TAKEN,   // another source took the player
    AKA_SP_EVENT_BLOCKED, // Bluetooth came on
    AKA_SP_EVENT_LOCAL,   // a file of the player's own started
} aka_sp_event_t;

typedef enum {
    AKA_SP_LOGGED_OUT, // only visible on the network
    AKA_SP_CONNECTING, // or waiting to try again
    AKA_SP_ONLINE,     // logged in
} aka_sp_state_t;

typedef struct aka_sp_core aka_sp_core_t;

// NULL without memory. `port` and the texts are copied.
aka_sp_core_t *aka_sp_core_new(const aka_sp_port_t *port, const char *device_id,
                               const char *name);
// Stops what plays, disconnects and frees.
void aka_sp_core_free(aka_sp_core_t *core);

// Logs in with these from the next step on, over any login there is.
void aka_sp_core_login(aka_sp_core_t *core, const aka_sp_creds_t *creds);
// The same with the stored credentials, at the start.
void aka_sp_core_resume(aka_sp_core_t *core, const aka_sp_creds_t *stored);
// Logs out and forgets the stored credentials.
void aka_sp_core_forget(aka_sp_core_t *core);

// One round: the connection, a packet if one comes within `wait_ms`, timers.
void aka_sp_core_step(aka_sp_core_t *core, uint32_t wait_ms);
void aka_sp_core_event(aka_sp_core_t *core, aka_sp_event_t event, uint32_t value);
// The network came or went.
void aka_sp_core_network(aka_sp_core_t *core, bool up);

aka_sp_state_t aka_sp_core_state(const aka_sp_core_t *core);
bool aka_sp_core_playing(const aka_sp_core_t *core);
// The user's own volume, to be kept while the app may set another.
int aka_sp_core_user_volume(const aka_sp_core_t *core);
