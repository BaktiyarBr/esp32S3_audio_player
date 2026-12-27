// The core's track on the board's player: the fetch task, the source and the
// position. All calls but the events come from the session task.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_sp_core.h"

// Where "the track ended", "it starved" and "another source took the player" go;
// called from the player task.
typedef void (*aka_sp_player_event_fn)(aka_sp_event_t event, uint32_t generation);

void aka_sp_player_start(aka_sp_player_event_fn event);
// Stops the track and waits for the fetch tasks to end, at most `wait_ms`.
// false if one is still there.
bool aka_sp_player_end(uint32_t wait_ms);
// Whether an event of that generation is about the track that is loaded.
bool aka_sp_player_current(uint32_t generation);

// The port's functions of the same names.
aka_sp_play_result_t aka_sp_player_play(void *ctx, const char *url,
                                        const uint8_t key[AKA_SP_KEY_BYTES],
                                        const aka_session_info_t *info, uint32_t position_ms,
                                        aka_sp_may_start_fn may_start, void *arg);
bool aka_sp_player_pause(void *ctx, bool pause);
// Pause or resume from the calling task, without waiting for the session task.
// false if the player does not have our track.
bool aka_sp_player_toggle(void);
bool aka_sp_player_seek(void *ctx, uint32_t ms);
void aka_sp_player_stop(void *ctx);
uint32_t aka_sp_player_position_ms(void *ctx);
