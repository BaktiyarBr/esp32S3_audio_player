// What the player needs from the system: aka_player_rtos.c on the board, a fake
// in the host tests.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_events.h"
#include "aka_player_priv.h"

typedef enum {
    AKA_PLAYER_LOCK_QUEUE,
    AKA_PLAYER_LOCK_SESSION,
    AKA_PLAYER_LOCK_COUNT,
} aka_player_lock_t;

void aka_player_port_lock(aka_player_lock_t lock);
void aka_player_port_unlock(aka_player_lock_t lock);

// PSRAM if there is room there.
void *aka_player_port_alloc(size_t bytes);
void aka_player_port_free(void *memory); // NULL is allowed

uint32_t aka_player_port_random(void);
// A clock that only goes forward.
uint32_t aka_player_port_now_ms(void);

// On the default event loop, base AKA_EVENT.
void aka_player_port_post(aka_event_id_t id, const void *payload, size_t size);

// Runs aka_player_engine_handle(command) in the player task and waits for it.
esp_err_t aka_player_port_call(const aka_player_cmd_t *command);
