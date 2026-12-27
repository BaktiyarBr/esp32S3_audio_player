// Apple Media Service: what the iPhone says it plays. Plain C without NimBLE,
// tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_session.h"

#define AKA_AMS_SOURCE "PHONE"     // the session's name
#define AKA_AMS_IDLE "Phone idle"  // shown when the iPhone plays nothing

// RemoteCommandID, as written to the Remote Command characteristic.
typedef enum {
    AKA_AMS_CMD_PLAY,
    AKA_AMS_CMD_PAUSE,
    AKA_AMS_CMD_TOGGLE,
    AKA_AMS_CMD_NEXT,
    AKA_AMS_CMD_PREV,
    AKA_AMS_CMD_VOLUME_UP,
    AKA_AMS_CMD_VOLUME_DOWN,
    AKA_AMS_CMD_LIKE = 11,
    AKA_AMS_CMD_DISLIKE = 12,
} aka_ams_command_t;

typedef enum {
    AKA_AMS_PAUSED,
    AKA_AMS_PLAYING,
    AKA_AMS_REWINDING,
    AKA_AMS_FAST_FORWARDING,
} aka_ams_playback_t;

// Empty texts and zeros until the iPhone reports them.
typedef struct {
    char title[AKA_SESSION_TEXT_MAX];
    char artist[AKA_SESSION_TEXT_MAX];
    char album[AKA_SESSION_TEXT_MAX];
    uint32_t duration_ms;
    aka_ams_playback_t playback;
    int32_t rate_permille; // 1000 is normal speed, negative is backwards
    uint32_t elapsed_ms;   // at `reported_ms`
    uint32_t reported_ms;  // our clock
    int volume_percent;
} aka_ams_state_t;

// Takes one Entity Update notification. False: not understood, `state` is as it
// was.
bool aka_ams_apply(aka_ams_state_t *state, const uint8_t *data, size_t length,
                   uint32_t now_ms);

// The position of the track at `now_ms`.
uint32_t aka_ams_position(const aka_ams_state_t *state, uint32_t now_ms);

// What the now-playing screen is to show. `state` NULL: no iPhone.
void aka_ams_session_info(const aka_ams_state_t *state, uint32_t now_ms,
                          aka_session_info_t *out);

// A Remote Command notification: the commands on offer, bit n for command n.
uint32_t aka_ams_commands(const uint8_t *data, size_t length);

// Cuts off a UTF-8 character that a length limit has split.
void aka_utf8_trim(char *text);
