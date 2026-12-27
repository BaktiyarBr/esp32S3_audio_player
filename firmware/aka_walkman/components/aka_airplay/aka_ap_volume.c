// See aka_ap_volume.h.
#include "aka_ap_volume.h"

#include <math.h>

#define SLIDER_DB 30.0f
#define MUTE_DB (-144.0f)
#define PERCENT_MAX 100
// A step after a long pause is no larger than one after this much time.
#define STEP_MS_MAX 200u

static int clamp(int percent)
{
    return percent < 0 ? 0 : percent > PERCENT_MAX ? PERCENT_MAX : percent;
}

int aka_ap_volume_percent(float airplay_db)
{
    if (!(airplay_db > -SLIDER_DB)) { // NaN included: silent
        return 0;
    }
    if (airplay_db >= 0.0f) {
        return PERCENT_MAX;
    }
    return clamp((int)lroundf((airplay_db + SLIDER_DB) / SLIDER_DB * PERCENT_MAX));
}

float aka_ap_volume_airplay_db(int percent)
{
    const int in_range = clamp(percent);
    return in_range == 0 ? MUTE_DB
                         : -SLIDER_DB + SLIDER_DB * (float)in_range / (float)PERCENT_MAX;
}

aka_ap_volume_t aka_ap_volume_start(int now)
{
    return (aka_ap_volume_t){.target = -1, .user = now, .seen = now};
}

aka_ap_volume_t aka_ap_volume_guard(aka_ap_volume_t volume, uint32_t now_ms)
{
    volume.guarded = true;
    volume.guard_ms = now_ms;
    return aka_ap_volume_cancel(volume);
}

aka_ap_volume_t aka_ap_volume_cancel(aka_ap_volume_t volume)
{
    volume.target = -1;
    return volume;
}

aka_ap_volume_t aka_ap_volume_set_by_user(aka_ap_volume_t volume, int percent)
{
    volume.user = percent;
    volume.seen = percent;
    volume.target = -1;
    return volume;
}

aka_ap_volume_t aka_ap_volume_observe(aka_ap_volume_t volume, int now)
{
    if (now == volume.seen) {
        return volume;
    }
    if (now > volume.seen) {
        return aka_ap_volume_set_by_user(volume, now);
    }
    volume.user = now < volume.user ? now : volume.user;
    volume.seen = now;
    return aka_ap_volume_cancel(volume);
}

aka_ap_volume_t aka_ap_volume_request(aka_ap_volume_t volume, int percent, int now,
                                      uint32_t now_ms)
{
    volume = aka_ap_volume_observe(volume, now);
    int wanted = clamp(percent);
    if (volume.guarded && now_ms - volume.guard_ms < AKA_AP_VOLUME_GUARD_MS) {
        wanted = wanted < now ? wanted : now;
    } else {
        volume.guarded = false;
    }
    // A target above the present one keeps the pace it has.
    if (volume.target <= now) {
        volume.stepped_ms = now_ms;
    }
    volume.target = wanted;
    return volume;
}

aka_ap_volume_t aka_ap_volume_step(aka_ap_volume_t volume, int now, uint32_t now_ms, int *next)
{
    *next = -1;
    volume = aka_ap_volume_observe(volume, now);
    if (volume.target < 0) {
        return volume;
    }
    if (volume.target <= now) {
        *next = volume.target < now ? volume.target : -1;
        volume.seen = volume.target;
        volume.target = -1;
        return volume;
    }
    const uint32_t passed = now_ms - volume.stepped_ms;
    const uint32_t counted = passed < STEP_MS_MAX ? passed : STEP_MS_MAX;
    const int rise = (int)(counted * AKA_AP_VOLUME_RISE_PER_S / 1000u);
    if (rise == 0) {
        return volume;
    }
    *next = volume.target - now <= rise ? volume.target : now + rise;
    volume.seen = *next;
    volume.stepped_ms = now_ms;
    if (*next == volume.target) {
        volume.target = -1;
    }
    return volume;
}

int aka_ap_volume_leave(aka_ap_volume_t volume, int now)
{
    volume = aka_ap_volume_observe(volume, now);
    return now > volume.user ? volume.user : -1;
}
