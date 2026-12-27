// What the plug logic needs from the system: aka_hp_port_idf.c on the board, a
// fake in the host tests.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_cs43131.h"
#include "esp_err.h"

typedef enum {
    AKA_HP_READ_ABSENT,
    AKA_HP_READ_PRESENT,
    AKA_HP_READ_UNKNOWN, // debouncing: neither said yet
    AKA_HP_READ_OFF,     // the DAC is off or does not answer
} aka_hp_read_t;

aka_hp_read_t aka_hp_port_read(void);
// The DAC is waking and whoever wants sound is waiting for aka_hp_logic_wake().
bool aka_hp_port_waking(void);
// How often the DAC has been powered up, seen from outside or not.
unsigned aka_hp_port_power_ups(void);
// aka_hp_gate_lift(): only for a plug just measured or proven the same.
void aka_hp_port_lift(void);
// Whether that happened; true once.
bool aka_hp_port_wake_missed(void);
void aka_hp_port_wait_ms(uint32_t ms);
// aka_cs43131_measure_load.
esp_err_t aka_hp_port_measure_load(float *ohm);

// The gain on the DAC now; false while it is off.
bool aka_hp_port_gain_now(aka_cs43131_gain_t *out);
esp_err_t aka_hp_port_set_gain(aka_cs43131_gain_t gain);

// The volume that new headphones start at, at most.
int aka_hp_port_start_volume(void);
// The player's volume, 0..100.
int aka_hp_port_volume(void);
esp_err_t aka_hp_port_set_volume(int volume);

// The settings: whether the gain follows the measurement, else what it is.
bool aka_hp_port_auto(void);
aka_cs43131_gain_t aka_hp_port_manual_gain(void);

// Pauses what plays, with a fade-out. true: something was playing and now it is
// paused (or the output is held), false: nothing played.
bool aka_hp_port_pause(void);
// Starts again what _pause() stopped, unless the user has paused, stopped or
// started something since.
void aka_hp_port_resume(void);
// The user's own playback is running.
bool aka_hp_port_playing(void);

// Looks up the profile for a load of `ohm`. `*gain` comes in as the gain for
// that load and is changed if the profile names another one. false: the profiles
// file is there but cannot be used.
bool aka_hp_port_profile_find(float ohm, aka_cs43131_gain_t *gain);
// Whether what _find() found takes attenuation away: a profile with less preamp
// than the one in force, or none at all.
bool aka_hp_port_profile_louder(void);
// Puts what _find() found in force.
void aka_hp_port_profile_apply(void);

void aka_hp_port_toast(const char *text);
