// What aka_msc_guard.c saw while the card was mounted.
#pragma once

#include <stdbool.h>

// True once after a mount that found the dirty flag set and cleared it.
bool aka_msc_guard_take_not_ejected(void);
