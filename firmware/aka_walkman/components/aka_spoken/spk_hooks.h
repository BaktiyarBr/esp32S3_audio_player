// The two places where the component hooks into other components at link time,
// and what MX2 and MX3 do. Plain C, tested on the host.
//
// TEMPORARY (ticket 048), both with a follow-up for the component concerned:
// - --wrap=aka_player_track_duration_ms: aka_player has no public way to learn
//   that a track has started. aka_player_current_path() (ticket 049) gives the
//   file that is heard, but not whether it started anew: the same file played
//   again has to be resumed again. (The now-playing screen of ticket 023 wraps
//   aka_player_report_describe for the same; a symbol can be wrapped by one
//   component only.)
// - --wrap=aka_session_cmd: there is no way for a component to say what "next"
//   and "previous" mean for what plays.
#pragma once

#include "aka_events.h"
#include "spk_keys.h"

// A key event. It must not wait for the player: what follows is handed to
// spk_port_do().
void spk_hooks_key(const aka_event_key_t *event);
// Carries out `act`; from the component's task.
void spk_hooks_act(spk_do_t act);
// Forgets the state of the keys (host tests).
void spk_hooks_reset(void);

// ---- the port ----

// Has spk_hooks_act(act) called from the component's task.
void spk_port_do(spk_do_t act);
