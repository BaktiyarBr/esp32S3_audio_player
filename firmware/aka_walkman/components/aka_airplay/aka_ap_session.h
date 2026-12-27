// The "AirPlay" now-playing session (ticket 015). The player's keys arrive as
// messages to the control task; every call below is that task's.
#pragma once

#include <stdint.h>

#include "aka_session.h"
#include "esp_err.h"
#include "playback_events.h"

esp_err_t aka_ap_session_register(void);
void aka_ap_session_unregister(void);

// A sender's stream plays or is paused; the session becomes the active one.
void aka_ap_session_state(aka_session_state_t state, bool show, uint32_t now_ms);
// The sender left: the local player's session is the active one again.
void aka_ap_session_end(void);
// The local player started: its session is the active one, ours is paused.
void aka_ap_session_yield(uint32_t now_ms);

// Parts of the information, as the sender reports them.
void aka_ap_session_metadata(const playback_metadata_t *meta, uint32_t now_ms);
void aka_ap_session_cover(const uint8_t *bits, uint32_t now_ms);

// Once a second while playing: the position moves on.
void aka_ap_session_tick(uint32_t now_ms);
