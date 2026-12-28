// The remote control frames of Spotify Connect ("spirc"), which travel in
// mercury messages: what the app asks for, and the player's answer about itself.
// Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_SP_IDENT_MAX 64    // with the terminator
#define AKA_SP_CONTEXT_MAX 256 // likewise, of the context's address
#define AKA_SP_TRACKS_MAX 4000
#define AKA_SP_TRACK_BYTES_MAX (256 * 1024)
#define AKA_SP_VOLUME_FULL 65535u

typedef enum {
    AKA_SP_FRAME_HELLO = 1,
    AKA_SP_FRAME_GOODBYE = 2,
    AKA_SP_FRAME_PROBE = 3,
    AKA_SP_FRAME_NOTIFY = 10,
    AKA_SP_FRAME_LOAD = 20,
    AKA_SP_FRAME_PLAY = 21,
    AKA_SP_FRAME_PAUSE = 22,
    AKA_SP_FRAME_PLAY_PAUSE = 23,
    AKA_SP_FRAME_SEEK = 24,
    AKA_SP_FRAME_PREV = 25,
    AKA_SP_FRAME_NEXT = 26,
    AKA_SP_FRAME_VOLUME = 27,
    AKA_SP_FRAME_SHUFFLE = 28,
    AKA_SP_FRAME_REPEAT = 29,
    AKA_SP_FRAME_VOLUME_DOWN = 31,
    AKA_SP_FRAME_VOLUME_UP = 32,
    AKA_SP_FRAME_REPLACE = 33,
    AKA_SP_FRAME_LOGOUT = 34,
} aka_sp_frame_type_t;

typedef enum {
    AKA_SP_STATUS_STOP = 0,
    AKA_SP_STATUS_PLAY = 1,
    AKA_SP_STATUS_PAUSE = 2,
    AKA_SP_STATUS_LOADING = 3,
} aka_sp_status_t;

// A frame as it came. `state` points into the data it was read from.
typedef struct {
    char ident[AKA_SP_IDENT_MAX];
    uint32_t type;
    bool for_us; // not our own, and addressed to everyone or to us
    uint32_t seek_ms;
    uint32_t volume; // 0..65535
    bool sender_active;
    int64_t sender_active_since; // 0 if it does not say
    const uint8_t *state;        // NULL without one
    size_t state_len;
    uint32_t index;       // of the track to play, from the state
    uint32_t position_ms; // likewise
    uint32_t status;      // likewise
    char context[AKA_SP_CONTEXT_MAX];
} aka_sp_frame_t;

// The track list of the last Load or Replace, kept as it came so that it can be
// told back.
typedef struct {
    uint8_t *data;    // the entries, one behind the other
    uint32_t *starts; // where each begins, and where the last one ends
    size_t count;
    bool cut; // entries did not fit and were left out
} aka_sp_tracks_t;

// What the player says about itself.
typedef struct {
    const char *ident; // the device id
    const char *name;
    uint32_t number; // counts the frames sent
    uint32_t type;
    uint32_t volume; // 0..65535
    bool active;
    int64_t active_since; // ms; 0 while never active
    uint32_t status;
    uint32_t position_ms;
    int64_t measured_at; // ms, when position_ms was right
    uint32_t index;
    const char *context;            // "" for none
    const aka_sp_tracks_t *tracks; // NULL for none
    int64_t now_ms;
    const char *recipient; // NULL: everyone
} aka_sp_own_t;

// false for a damaged message.
bool aka_sp_spirc_read(const uint8_t *data, size_t len, const char *own_ident,
                       aka_sp_frame_t *frame);

// The frame for `own`; returns its length, 0 if it does not fit.
size_t aka_sp_spirc_write(const aka_sp_own_t *own, uint8_t *out, size_t size);

// Takes the track list of a frame's state, over the one before. false without
// memory or for a damaged state; the list is then empty.
bool aka_sp_tracks_take(aka_sp_tracks_t *tracks, const uint8_t *state, size_t len);
void aka_sp_tracks_free(aka_sp_tracks_t *tracks);
// The id of entry `index` and whether it is a podcast episode. false if there is
// no such entry or it names nothing that can be played.
bool aka_sp_tracks_get(const aka_sp_tracks_t *tracks, size_t index, uint8_t gid[16],
                       bool *episode);
