// See aka_dlna_volume.h. Plain C, tested on the host.
#include "aka_dlna_volume.h"

#define STEP_MS_MAX 200u // a late call does not make a leap

aka_dlna_volume_t aka_dlna_volume_start(int now)
{
    return (aka_dlna_volume_t){.target = -1, .before_mute = -1, .user = now, .seen = now};
}

// Takes in a volume that is not the one last seen: the user's own doing.
static aka_dlna_volume_t observe(aka_dlna_volume_t volume, int now)
{
    if (now != volume.seen) {
        volume.seen = now;
        volume.user = now;
        volume.target = -1;
        volume.before_mute = -1;
    }
    return volume;
}

aka_dlna_volume_t aka_dlna_volume_guard(aka_dlna_volume_t volume, uint32_t now_ms)
{
    volume.guarded = true;
    volume.guard_ms = now_ms;
    return volume;
}

aka_dlna_volume_t aka_dlna_volume_request(aka_dlna_volume_t volume, int percent, int now,
                                          uint32_t now_ms)
{
    volume = observe(volume, now);
    if (volume.before_mute >= 0) {
        volume.before_mute = percent; // heard once it is unmuted
        return volume;
    }
    volume.target = percent;
    volume.stepped_ms = now_ms;
    return volume;
}

aka_dlna_volume_t aka_dlna_volume_mute(aka_dlna_volume_t volume, bool on, int now,
                                       uint32_t now_ms)
{
    volume = observe(volume, now);
    if (on && volume.before_mute < 0) {
        volume.before_mute = volume.target >= 0 ? volume.target : now;
        volume.target = 0;
    } else if (!on && volume.before_mute >= 0) {
        volume.target = volume.before_mute;
        volume.before_mute = -1;
        volume.stepped_ms = now_ms;
    }
    return volume;
}

aka_dlna_volume_t aka_dlna_volume_step(aka_dlna_volume_t volume, int now, uint32_t now_ms,
                                       bool heard, int *next)
{
    *next = -1;
    volume = observe(volume, now);
    if (volume.guarded && now_ms - volume.guard_ms >= AKA_DLNA_VOLUME_GUARD_MS) {
        volume.guarded = false;
    }
    if (volume.target < 0) {
        return volume;
    }
    if (volume.target <= now) {
        *next = volume.target < now ? volume.target : -1;
        volume.seen = volume.target;
        volume.target = -1;
        return volume;
    }
    if (!heard || volume.guarded) {
        volume.stepped_ms = now_ms; // the wait does not count towards the rise
        return volume;
    }
    const uint32_t passed = now_ms - volume.stepped_ms;
    const uint32_t counted = passed < STEP_MS_MAX ? passed : STEP_MS_MAX;
    const int rise = (int)(counted * AKA_DLNA_VOLUME_RISE_PER_S / 1000u);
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

int aka_dlna_volume_report(aka_dlna_volume_t volume, int now)
{
    volume = observe(volume, now);
    if (volume.before_mute >= 0) {
        return volume.before_mute;
    }
    return volume.target >= 0 ? volume.target : now;
}

bool aka_dlna_volume_muted(aka_dlna_volume_t volume, int now)
{
    return observe(volume, now).before_mute >= 0;
}

int aka_dlna_volume_leave(aka_dlna_volume_t volume, int now)
{
    volume = observe(volume, now);
    const bool muted = volume.before_mute >= 0;
    return now > volume.user || (muted && now != volume.user) ? volume.user : -1;
}
