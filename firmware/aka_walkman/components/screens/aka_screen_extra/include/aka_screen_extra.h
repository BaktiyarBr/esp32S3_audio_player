// The extra screens: boot splash, spectrum and VU meter, source picker, battery
// and charging screens, firmware update progress, error screens and the lock
// notice. Screen names for aka_ui_show(): "spectrum", "vu", "sources".
//
// A component that shows progress or errors lists aka_screen_extra in its
// PRIV_REQUIRES. Both functions may be called from any task.
#pragma once

#include "esp_err.h"

// Shows the update progress screen. `percent` is cut to 0..100; `text` (UTF-8,
// copied, up to two lines of 14 characters) says what is going on.
// ESP_ERR_INVALID_ARG for a NULL text; else as aka_ui_show().
esp_err_t aka_ui_progress(int percent, const char *text);

// Shows the error screen for a code: "E01" no SD card, "E02" DAC fault, "E03"
// update failed. Another code shows as "E?? <code>". It replaces the progress
// screen and stays until select or back.
// ESP_ERR_INVALID_ARG for NULL or an empty code; else as aka_ui_show().
esp_err_t aka_ui_error(const char *code);
