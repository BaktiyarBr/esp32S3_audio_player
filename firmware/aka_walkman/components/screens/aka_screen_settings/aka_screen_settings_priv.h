// Shared inside the settings screen. The port is aka_screen_settings_idf.c on
// the board and a fake in the host tests.
#pragma once

#include <stddef.h>

#include "aka_settings.h"

#define AKA_SCREEN_SETTINGS_RESET "factory_reset" // the target of that row
#define AKA_SCREEN_SETTINGS_ABOUT "settings_about"

// ---------------- values (aka_screen_settings_values.c) ----------------

// The value of a setting's row as shown; "" for a row that opens a screen.
void aka_screen_settings_value(const char *target, char *out, size_t size);
// The value `steps` notches away, within what the menu offers.
int32_t aka_screen_settings_step(const aka_setting_t *setting, int32_t value, int steps);

// Hands the settings `look` and `motion` to the UI.
void aka_screen_settings_apply_looks(void);

// Puts the main menu's entry into the language that was read.
void aka_screen_settings_translate(void);

// ---------------- port ----------------

// Draws the screen again when a setting changes, while `visible`.
void aka_screen_settings_port_watch(bool visible);
// The firmware's and the framework's version, for the About screen.
const char *aka_screen_settings_port_version(void);
const char *aka_screen_settings_port_idf(void);
// Logs what is left of the calling task's stack.
void aka_screen_settings_port_log_stack(void);
