// What mode "airplay" starts and stops (aka_ap_mode.c, aka_ap_ctrl.c).
#pragma once

#include "esp_err.h"

// Returns when the receiver is up, or when it failed and is down again.
esp_err_t aka_ap_ctrl_start(void);
// Returns when everything is silent, ended and freed.
esp_err_t aka_ap_ctrl_stop(void);
