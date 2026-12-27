// Between the parts of aka_airplay. Upstream's tasks have their stacks in PSRAM
// and may not wait for much, so what they report goes as a message to the
// control task (aka_ap_ctrl.c), which alone talks to the rest of the player.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_session.h"
#include "playback_events.h"

#define AKA_AP_DEVICE_NAME_MAX 50 // `<12 hex>@<name>` is one mDNS label of 63

typedef enum {
    AKA_AP_MSG_STOP,          // leave the mode
    AKA_AP_MSG_SETTINGS,      // a setting changed
    AKA_AP_MSG_WIFI_UP,
    AKA_AP_MSG_WIFI_DOWN,
    AKA_AP_MSG_LOCAL_PLAY,    // the local player took the output
    AKA_AP_MSG_SENDER,        // a sender connected
    AKA_AP_MSG_VOLUME,        // value: the sender's slider, percent
    AKA_AP_MSG_USER_VOLUME,   // value: set on the player, percent
    AKA_AP_MSG_PLAYING,
    AKA_AP_MSG_PAUSED,
    AKA_AP_MSG_DISCONNECTED,
    AKA_AP_MSG_METADATA,      // meta
    AKA_AP_MSG_COVER,         // cover
    AKA_AP_MSG_PLAY_PAUSE,    // the player's keys
    AKA_AP_MSG_NEXT,
    AKA_AP_MSG_PREV,
} aka_ap_msg_type_t;

typedef struct {
    aka_ap_msg_type_t type;
    int value;
    union {
        playback_metadata_t meta;
        uint8_t cover[AKA_SESSION_COVER_BYTES];
    };
} aka_ap_msg_t;

// From any task. Lost, with a warning, if the control task is far behind or the
// mode is not on.
void aka_ap_ctrl_post(const aka_ap_msg_t *msg);

// The name senders see. Set before anything of upstream's runs.
void aka_ap_glue_set_name(const char *name);

// The sender asked for something the player cannot do (patched into upstream).
void aka_airplay_unsupported(const char *what);
// Cover art from the sender, JPEG or PNG (patched into upstream).
void aka_airplay_artwork(const uint8_t *data, size_t len);
