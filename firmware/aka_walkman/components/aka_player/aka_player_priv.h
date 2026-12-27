// Shared inside aka_player.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_player.h"

#define AKA_PLAYER_TAG "play"
#define AKA_PLAYER_LOCAL_SOURCE "local"
#define AKA_PLAYER_IDLE UINT32_MAX // nothing to do until a command comes

#define AKA_PLAYER_CHUNK_FRAMES 2048 // decoded per step, into internal RAM
// Room for what a transform makes of one chunk.
#define AKA_PLAYER_TRANSFORM_FRAMES (3 * AKA_PLAYER_CHUNK_FRAMES)

// ---------------- commands to the player task ----------------

typedef enum {
    AKA_PLAYER_OP_PLAY,
    AKA_PLAYER_OP_PLAY_QUEUE,
    AKA_PLAYER_OP_PLAY_SRC,
    AKA_PLAYER_OP_PAUSE,
    AKA_PLAYER_OP_RESUME,
    AKA_PLAYER_OP_TOGGLE,
    AKA_PLAYER_OP_STOP,
    AKA_PLAYER_OP_NEXT,
    AKA_PLAYER_OP_PREV,
    AKA_PLAYER_OP_SEEK,
    AKA_PLAYER_OP_TRANSFORM,
    AKA_PLAYER_OP_GAPLESS,
    AKA_PLAYER_OP_SHUTDOWN,
    AKA_PLAYER_OP_CURRENT_PATH,
} aka_player_op_t;

// The caller waits for the command, so the pointers stay valid.
typedef struct {
    aka_player_op_t op;
    const char *path;
    aka_src_t *src;
    const char *hint;
    const aka_session_info_t *info;
    uint32_t ms;
    bool on; // gapless
    aka_player_transform_fn transform;
    void *transform_ctx;
    char *path_out; // current path
    size_t path_out_size;
} aka_player_cmd_t;

// ---------------- the engine: one task, no locks of its own ----------------

// Allocates the decode buffer. ESP_ERR_NO_MEM without memory.
esp_err_t aka_player_engine_init(void);
esp_err_t aka_player_engine_handle(const aka_player_cmd_t *command);
// One piece of work. Returns how long there is nothing to do, in milliseconds,
// or AKA_PLAYER_IDLE. `now_ms` is a clock that only goes forward.
uint32_t aka_player_engine_step(uint32_t now_ms);

// ---------------- queue: what the engine uses ----------------

// Each moves the current entry and returns it. false: there is none, and the
// current entry stays where it is.
bool aka_player_queue_first(aka_queue_entry_t *out);
// `natural`: the track ran out, so repeat one gives it again.
bool aka_player_queue_next(bool natural, aka_queue_entry_t *out);
// What _next() would give, without moving.
bool aka_player_queue_peek(bool natural, aka_queue_entry_t *out);
bool aka_player_queue_prev(aka_queue_entry_t *out);
// Something outside the queue plays: no entry is current any more.
void aka_player_queue_leave(void);
// Frees everything and restores the defaults (host tests).
void aka_player_queue_reset(void);
// Fisher-Yates over 0..count-1, the same result for the same seed.
void aka_player_shuffle(uint16_t *order, size_t count, uint32_t seed);

// ---------------- playlists ----------------

typedef struct {
    size_t added;
    size_t missing; // entries whose file is not there: logged and skipped
} aka_player_playlist_result_t;

typedef esp_err_t (*aka_player_add_fn)(const aka_queue_entry_t *entry);

// Reads an M3U, M3U8, PLS or CUE file, by its extension, and calls `add` for
// each entry. ESP_ERR_NOT_FOUND: no such playlist. ESP_ERR_NOT_SUPPORTED: not
// a playlist extension. An error of `add` ends the load and is returned.
esp_err_t aka_player_playlist_load(const char *path, aka_player_add_fn add,
                                   aka_player_playlist_result_t *result);

// ---------------- sessions ----------------

// Publishes to the session of the local player.
void aka_player_session_publish_local(const aka_session_info_t *info);
// Host tests: forget every other session.
void aka_player_session_reset(void);
