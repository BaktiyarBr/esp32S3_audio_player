// Shared by the two halves of the core: aka_sp_core.c (the connection and the
// login) and aka_sp_play.c (the remote control and playback).
#pragma once

#include "aka_sp_core.h"
#include "aka_sp_mercury.h"
#include "aka_sp_spirc.h"
#include "aka_sp_volume.h"

#define AKA_SP_TAG "spotify"
#define AKA_SP_HOST_MAX 96
#define AKA_SP_HOSTS 3
#define AKA_SP_URL_MAX 1536 // of a CDN address with its token
#define AKA_SP_TOKEN_MAX 512
#define AKA_SP_REPLY_BYTES (64 * 1024) // JSON and covers
// Room for the frame that tells our state. A longer track list is left out: the
// frame has to fit into one packet.
#define AKA_SP_FRAME_BYTES (62 * 1024)

typedef enum {
    AKA_SP_LOAD_NONE,
    AKA_SP_LOAD_META, // waiting for the metadata
    AKA_SP_LOAD_KEY,  // waiting for the audio key
} aka_sp_load_t;

struct aka_sp_core {
    aka_sp_port_t port;
    char device_id[AKA_SP_DEVICE_ID_CHARS + 1];
    char name[32];

    // ---- connection (aka_sp_core.c) ----
    aka_sp_creds_t creds;
    aka_sp_creds_t kept; // what is stored, as far as known; auth_len 0: nothing
    bool unsaved;        // another user's login, stored once it is Premium
    aka_sp_state_t state;
    bool network;
    bool connected; // there is a socket
    bool welcomed;
    aka_sp_ap_t ap;
    aka_sp_mercury_t mercury;
    uint8_t *packet; // AKA_SP_AP_BUFFER_BYTES
    uint8_t *frame;  // AKA_SP_FRAME_BYTES, for what is sent
    uint8_t *request; // a mercury request around a frame
    uint8_t *reply;  // AKA_SP_REPLY_BYTES, of HTTPS
    char hosts[AKA_SP_HOSTS][AKA_SP_HOST_MAX];
    int host_count;
    int host;
    uint32_t retry_at;
    uint32_t retry_ms;
    uint32_t heard_at; // the last packet
    uint32_t login_at;
    unsigned refusals; // of the login, in a row
    uint64_t sequence; // of mercury requests
    uint64_t subscribed; // the subscription's sequence
    int64_t clock_offset; // server time minus now_ms
    char country[3];

    // ---- playback (aka_sp_play.c) ----
    aka_sp_tracks_t tracks;
    size_t index;
    char context[AKA_SP_CONTEXT_MAX];
    aka_sp_status_t status;
    uint32_t position_ms;
    int64_t measured_at;
    bool active;
    int64_t active_since;
    uint32_t frame_number;
    bool loaded;       // the player has our track
    bool start_paused; // of the load under way
    bool reload;       // the connection went during a load: load again
    uint32_t lost_at;  // when it went
    uint32_t begun_ms; // where the sound last started
    aka_sp_load_t load;
    uint32_t load_at;
    uint64_t meta_sequence;
    uint32_t key_sequence;
    aka_sp_meta_t meta;
    bool episode;
    uint8_t key[AKA_SP_KEY_BYTES];
    bool has_key; // for meta.file
    aka_session_info_t info;
    unsigned failures; // tracks in a row that would not play
    unsigned starved;  // times in a row for this track
    unsigned stale;    // steps in which what waits may be older than a local pick
    char token[AKA_SP_TOKEN_MAX];
    uint32_t token_until;
    char url[AKA_SP_URL_MAX];
    uint32_t published_at;
    aka_sp_volume_t volume;
    int shown;         // the volume the app was last told
    uint32_t seen_ms;  // the position last seen, at moved_at: sound is heard
    uint32_t moved_at; // while it goes on
};

// aka_sp_core.c
uint32_t aka_sp_core_now(const aka_sp_core_t *core);
int64_t aka_sp_core_time(const aka_sp_core_t *core); // ms since 1970, the server's
// A mercury request about `uri`; returns its sequence, 0 if it was not sent.
uint64_t aka_sp_core_request(aka_sp_core_t *core, uint8_t command, const char *uri,
                             const char *method, const void *part, size_t len);

// aka_sp_play.c
void aka_sp_play_reset(aka_sp_core_t *core); // nothing loaded, nothing listed
void aka_sp_play_frame(aka_sp_core_t *core, const uint8_t *data, size_t len);
void aka_sp_play_meta(aka_sp_core_t *core, const aka_sp_mercury_message_t *message);
void aka_sp_play_key(aka_sp_core_t *core, bool ok, const uint8_t *data, size_t len);
void aka_sp_play_step(aka_sp_core_t *core);
void aka_sp_play_notify(aka_sp_core_t *core, const char *recipient, uint32_t type);
// Stops what plays and tells the screens.
void aka_sp_play_halt(aka_sp_core_t *core);
