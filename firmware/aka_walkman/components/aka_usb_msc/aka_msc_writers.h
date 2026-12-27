// Waiting for the player's writers before its card is unmounted: a save that is
// cut off in the middle would be lost. Some are only set off by the stop of the
// player (the spoken positions of aka_spoken, in its own task), so a moment
// without an open file is not enough. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define AKA_MSC_WRITERS_POLL_MS 20

// true once writing() has said no for `quiet_ms` in a row, false if that has not
// happened after `timeout_ms`. sleep_ms() is called between two looks.
bool aka_msc_writers_wait(bool (*writing)(void), void (*sleep_ms)(uint32_t ms),
                          uint32_t quiet_ms, uint32_t timeout_ms);
