// The gain a load calls for, and whether two readings of it can be trusted.
#pragma once

#include <stdbool.h>

#include "aka_cs43131.h"

#define AKA_HP_MID_FROM_OHM 32.0f   // below: low
#define AKA_HP_HIGH_ABOVE_OHM 150.0f // above: high
#define AKA_HP_OHM_MIN 8.0f
#define AKA_HP_OHM_MAX 1200.0f

// Low for anything that is not a number in 8..1200.
aka_cs43131_gain_t aka_hp_gain_for_ohm(float ohm);
const char *aka_hp_gain_name(aka_cs43131_gain_t gain);
// Two readings, each in 8..1200 and no further apart than 15 % of the lower one
// or 2 ohm, whichever is more. `*ohm` gets the lower one.
bool aka_hp_readings_agree(float first, float second, float *ohm);
