// The one now-playing interface. Each source of sound (the local player, a
// network receiver, ...) registers a session, publishes what it plays, and gets
// the key commands while it is the active one. Screens read the active session.
// Every call may come from any task.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_events.h"
#include "esp_err.h"

#define AKA_SESSION_TEXT_MAX 128  // with the terminator
#define AKA_SESSION_FORMAT_MAX 24 // with the terminator
#define AKA_SESSION_COVER_BYTES 128
#define AKA_SESSION_MAX 8 // with the local player

typedef enum {
    AKA_SESSION_STOPPED,
    AKA_SESSION_PLAYING,
    AKA_SESSION_PAUSED,
} aka_session_state_t;

typedef struct {
    char source[AKA_EVENT_NAME_LEN]; // "local" for the player
    char title[AKA_SESSION_TEXT_MAX];
    char artist[AKA_SESSION_TEXT_MAX];
    char album[AKA_SESSION_TEXT_MAX];
    char format[AKA_SESSION_FORMAT_MAX]; // e.g. "FLAC 24/96"
    uint32_t duration_ms;                // 0 if unknown
    uint32_t position_ms;
    aka_session_state_t state;
    bool has_cover;
    uint8_t cover[AKA_SESSION_COVER_BYTES]; // 32 x 32, 1 bit
} aka_session_info_t;

// What a source can do; NULL for what it cannot. Called from the task that
// calls aka_session_cmd().
typedef struct {
    esp_err_t (*play_pause)(void *ctx);
    esp_err_t (*next)(void *ctx);
    esp_err_t (*prev)(void *ctx);
    esp_err_t (*seek)(void *ctx, uint32_t ms);
    esp_err_t (*set_volume)(void *ctx, int percent);
    void *ctx;
} aka_session_ops_t;

typedef enum {
    AKA_SESSION_CMD_PLAY_PAUSE,
    AKA_SESSION_CMD_NEXT,
    AKA_SESSION_CMD_PREV,
    AKA_SESSION_CMD_SEEK,   // value: milliseconds
    AKA_SESSION_CMD_VOLUME, // value: percent
} aka_session_cmd_t;

typedef struct aka_session aka_session_t;

// `ops` is copied. ESP_ERR_NO_MEM when all sessions are taken.
esp_err_t aka_session_register(const char *source, const aka_session_ops_t *ops,
                               aka_session_t **out);
// The local player becomes active if `session` was. NULL is allowed.
void aka_session_unregister(aka_session_t *session);
// An empty info->source keeps the name given at registration.
esp_err_t aka_session_publish(aka_session_t *session, const aka_session_info_t *info);
// NULL: the local player. Posts AKA_EVENT_SESSION_CHANGED if it changes.
esp_err_t aka_session_activate(aka_session_t *session);
// What the active session last published.
esp_err_t aka_session_info(aka_session_info_t *out);
// To the active session. ESP_ERR_NOT_SUPPORTED if it cannot do that.
esp_err_t aka_session_cmd(aka_session_cmd_t cmd, int32_t value);
