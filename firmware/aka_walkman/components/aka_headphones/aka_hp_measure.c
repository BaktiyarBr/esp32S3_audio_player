#include <math.h>
#include <stddef.h>

#include "aka_hp_measure.h"

#define AGREE_SHARE 0.15f
#define AGREE_OHM 2.0f

static bool plausible(float ohm)
{
    return isfinite(ohm) && ohm >= AKA_HP_OHM_MIN && ohm <= AKA_HP_OHM_MAX;
}

aka_cs43131_gain_t aka_hp_gain_for_ohm(float ohm)
{
    if (!plausible(ohm) || ohm < AKA_HP_MID_FROM_OHM) {
        return AKA_CS43131_GAIN_LOW;
    }
    return ohm > AKA_HP_HIGH_ABOVE_OHM ? AKA_CS43131_GAIN_HIGH : AKA_CS43131_GAIN_MID;
}

const char *aka_hp_gain_name(aka_cs43131_gain_t gain)
{
    switch (gain) {
    case AKA_CS43131_GAIN_MID: return "mid";
    case AKA_CS43131_GAIN_HIGH: return "high";
    default: return "low";
    }
}

bool aka_hp_readings_agree(float first, float second, float *ohm)
{
    if (ohm == NULL || !plausible(first) || !plausible(second)) {
        return false;
    }
    const float lower = fminf(first, second);
    if (fabsf(first - second) > fmaxf(lower * AGREE_SHARE, AGREE_OHM)) {
        return false;
    }
    *ohm = lower;
    return true;
}
