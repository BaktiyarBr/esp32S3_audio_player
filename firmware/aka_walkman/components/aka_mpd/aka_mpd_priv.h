// Between the files of this component on the board.
#pragma once

#include "aka_mpd_core.h"

// How things stand; all zero while the mode is off.
void aka_mpd_rtos_view(aka_mpd_view_t *out);
// The task is there: the mode is on.
bool aka_mpd_rtos_running(void);
