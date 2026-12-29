// The hiding of secret settings in what the console echoes (aka_scrobble_mask.c).
#pragma once

#include "aka_console_priv.h"

// In place of aka_console's, and the ones they stand in for.
aka_line_event_t __wrap_aka_console_line_feed(aka_line_t *line, uint8_t byte);
aka_line_event_t __real_aka_console_line_feed(aka_line_t *line, uint8_t byte);
aka_console_split_result_t __wrap_aka_console_split(const char *line, aka_console_args_t *args);
aka_console_split_result_t __real_aka_console_split(const char *line, aka_console_args_t *args);
