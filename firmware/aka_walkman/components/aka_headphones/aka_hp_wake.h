// The hand-over between whoever wakes the DAC (aka_hp_standby.c) and the
// headphones task (aka_hp_task.c).
#pragma once

#include <stdbool.h>

// The DAC coming out of an idle power-down: the caller waits while the task
// decides gain and volume.
bool aka_hp_task_wake_busy(void); // a wake is under way
// false: the caller is the headphones task itself, or there is none yet.
bool aka_hp_task_wake_begin(void); // waits for a wake under way; true: call _end()
void aka_hp_task_wake(bool same_plug);
void aka_hp_task_wake_end(void);
// Sound must not be touched: nothing is paused or resumed meanwhile.
bool aka_hp_task_waking(void);
// The caller stopped waiting while the task was at it: it must not raise.
bool aka_hp_task_wake_abandoned(void);
// Somebody went on without a decision; true once.
bool aka_hp_task_take_missed(void);
bool aka_hp_task_missed_pending(void); // and _take_missed() has not run yet
// The task has looked at the jack within the last moments: what it last said
// about a plug still holds.
bool aka_hp_task_polled_lately(void);
