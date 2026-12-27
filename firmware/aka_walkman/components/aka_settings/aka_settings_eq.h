// The custom equaliser bands as the text of one setting.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

// The bands of the preset in use. false if they do not fit.
bool aka_settings_eq_print(char *out, size_t size);
// Whether the text is ten bands that can be set.
bool aka_settings_eq_valid(const char *text);
// Sets all ten bands; aka_dsp then uses the Custom preset.
// ESP_ERR_INVALID_ARG for a text that is not ten valid bands.
esp_err_t aka_settings_eq_apply(const char *text);
