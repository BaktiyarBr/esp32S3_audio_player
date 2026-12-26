#pragma once

#include "esp_err.h"

// Registers the /sdcard volume and starts the status poll. Safe to call again.
esp_err_t aka_sd_idf_setup(void);
