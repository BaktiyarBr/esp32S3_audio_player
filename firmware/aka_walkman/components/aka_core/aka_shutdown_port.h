// What the shutdown runner needs from the OS: FreeRTOS on the board
// (aka_shutdown_port.c), pthread in the host tests.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_shutdown.h"

uint32_t aka_shutdown_port_now_ms(void);

// Held for a whole run, so that runs never overlap.
void aka_shutdown_port_lock(void);
void aka_shutdown_port_unlock(void);

// Runs the handler for at most budget_ms. Returns false if it did not finish in
// time; it is then left running. On true, *rc holds its result.
bool aka_shutdown_port_call(aka_shutdown_t *handler, uint32_t budget_ms, esp_err_t *rc);
