// The two tasks of the client on the board, and what lyrion_mode.c asks of them.
#pragma once

#include <stdint.h>

#include "aka_session.h"
#include "esp_err.h"
#include "lyrion_core.h"

// `server`: the setting, "" to search the network. `session` stays the caller's.
// ESP_ERR_NO_MEM with everything released.
esp_err_t lyrion_task_start(const char *server, aka_session_t *session);
// Stops the sound, ends both tasks and frees what start took.
void lyrion_task_stop(void);
// A key for the server, or the local player taking over. From any task; does not
// wait.
void lyrion_task_key(lyrion_key_t key, int value);
void lyrion_task_yield(void);
// Looks for a server on the network (mDNS, then the Squeezebox broadcast).
bool lyrion_task_find(uint32_t wait_ms);
