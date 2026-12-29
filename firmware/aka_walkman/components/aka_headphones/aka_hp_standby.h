// The DAC keeps watching the jack over an idle power-down, so that headphones
// that stayed in need no new measurement when it comes back.
#pragma once

#include <stdbool.h>

#include "esp_err.h"

// Whether headphones are in and dealt with; said by the headphones task.
void aka_hp_standby_plugged(bool in);
// How often the DAC has been taken out of reset. It may be off and on again
// between two polls, which the plug state does not show.
unsigned aka_hp_standby_power_ups(void);
// Cuts a DAC that is waiting in standby, before the board goes off.
esp_err_t aka_hp_standby_off(void);
