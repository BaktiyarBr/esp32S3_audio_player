// The hiding of passwords in what is echoed (aka_wifi_mask.c).
#pragma once

#include <stddef.h>

// `line` with the password of a `wifi add` command replaced by ***.
void aka_wifi_mask_line(const char *line, char *out, size_t size);

// In place of aka_console's echo, and the one it stands in for.
void __wrap_aka_console_out_input(const char *typed, const char *added);
void __real_aka_console_out_input(const char *typed, const char *added);
