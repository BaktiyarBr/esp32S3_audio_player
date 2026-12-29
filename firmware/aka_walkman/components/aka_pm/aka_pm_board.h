// The parts of aka_pm that touch the chip, shared between its board files.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_pm_priv.h"

typedef enum {
    AKA_PM_WOKE_NOT, // keep_sleeping() said to stop
    AKA_PM_WOKE_INPUT,
    AKA_PM_WOKE_UART,
} aka_pm_wake_t;

// Light sleep until a control is used, the console receives something or
// `keep_sleeping` returns false. The encoder, its push and the tactile button
// wake at once; the MX keys are sampled every 200 ms. `cycles` counts the
// sleeps that took place.
aka_pm_wake_t aka_pm_sleep_run(bool (*keep_sleeping)(void), uint32_t *cycles);
// Keeps every pin of the board as it is during a light sleep.
void aka_pm_sleep_setup(void);
// A control is held down.
bool aka_pm_controls_held(void);

// The maximum CPU frequency; the minimum stays at AKA_PM_MHZ_IDLE. Safe to call
// from any task.
void aka_pm_set_max_mhz(int mhz);
int aka_pm_max_now_mhz(void);
// PCD8544 power-down. The display keeps its memory and can still be written.
void aka_pm_display(bool on);
// PM locks that are held: how many of each type. With `print`, each as a line.
typedef struct {
    int cpu;
    int apb;
    int no_sleep;
} aka_pm_locks_t;
aka_pm_locks_t aka_pm_locks(bool print);

// Whether the console holds off sleep: a command runs, or the last line or
// wake-up byte is less than `hold_ms` old.
bool aka_pm_console_holds(uint32_t hold_ms);
void aka_pm_console_note(void);
bool aka_pm_console_boost(void); // a benchmark runs
// The volume limit of a low battery, on every way to the volume.
void aka_pm_volume_limit(bool on);
bool aka_pm_volume_limited(void);
// From the wrapped audio engine: the output starts or stops.
void aka_pm_on_output(bool on);
// From the wrapped gauge poll.
void aka_pm_on_reading(aka_pm_reading_t reading);
// `pm status`
void aka_pm_print_status(void);
