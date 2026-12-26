// What the player tells others: events and the now-playing information.
#pragma once

#include "aka_codec.h"
#include "aka_events.h"
#include "aka_queue.h"
#include "aka_session.h"

// Posts an AKA_EVENT_PLAY_* event and logs "event <name><note>".
void aka_player_report_event(aka_event_id_t id, int queue_index, esp_err_t err,
                             const char *note);

// The session information of a file of the queue (`given` NULL), or of a byte
// source with what its component says about it.
void aka_player_report_describe(aka_session_info_t *info, const aka_queue_entry_t *entry,
                                const aka_session_info_t *given, const char *hint,
                                const aka_codec_info_t *codec);
