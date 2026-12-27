// What the console asks of the mode.
#pragma once

#include <stdbool.h>

#include "aka_sp_core.h"

#define AKA_SP_MODE "netclient:spotify"

// Whether the mode is on, and then where the login stands.
bool aka_sp_mode_state(aka_sp_state_t *state);
// Logs out and forgets the stored login, with the mode on or off.
void aka_sp_mode_forget(void);
