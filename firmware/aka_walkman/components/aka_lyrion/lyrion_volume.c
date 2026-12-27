// The volume the server may set. Plain C, tested on the host.
#include "lyrion_volume.h"

static int lower(int a, int b)
{
    return a < b ? a : b;
}

lyrion_volume_t lyrion_volume_connect(lyrion_volume_t last, int current, uint32_t now_ms)
{
    // Unchanged since the last connection set it: the user's own is still the
    // one from then, not what that server raised it to.
    const bool left_as_set = last.connected_ms != 0 && current == last.expected;
    return (lyrion_volume_t){.own = left_as_set ? last.own : current,
                             .target = current,
                             .expected = current,
                             .server = LYRION_VOLUME_NONE,
                             .connected_ms = now_ms,
                             .echo_until_ms = now_ms,
                             .step_ms = now_ms};
}

lyrion_volume_t lyrion_volume_hold(lyrion_volume_t v)
{
    v.target = v.expected;
    return v;
}

lyrion_volume_t lyrion_volume_server(lyrion_volume_t v, int wanted, uint32_t now_ms)
{
    const bool echo = (int32_t)(v.echo_until_ms - now_ms) > 0;
    const bool fresh = v.server == LYRION_VOLUME_NONE
                       || now_ms - v.connected_ms < LYRION_VOLUME_GRACE_MS;
    if (echo) {
        // The server's answer to a key of the player: its number is not ours.
    } else if (fresh) {
        v.target = lower(v.target, wanted);
    } else if (wanted > v.server) {
        v.target = wanted;
    } else if (wanted < v.server) {
        v.target = lower(v.target, wanted);
    }
    v.server = wanted;
    return v;
}

lyrion_volume_t lyrion_volume_user(lyrion_volume_t v, int chosen, uint32_t now_ms)
{
    v.own = chosen;
    v.target = chosen;
    v.expected = chosen;
    v.echo_until_ms = now_ms + LYRION_VOLUME_ECHO_MS;
    return v;
}

lyrion_volume_t lyrion_volume_tick(lyrion_volume_t v, int current, uint32_t now_ms, int *set)
{
    *set = LYRION_VOLUME_NONE;
    if (current != v.expected) {
        // Set elsewhere (the settings menu, a low battery): the user's now.
        v.own = current;
        v.target = current;
        v.expected = current;
        return v;
    }
    if (current > v.target) {
        *set = v.target;
    } else if (current < v.target && now_ms - v.step_ms >= LYRION_VOLUME_STEP_MS) {
        *set = current + 1;
        v.step_ms = now_ms;
    }
    if (*set != LYRION_VOLUME_NONE) {
        v.expected = *set;
    }
    return v;
}

int lyrion_volume_leave(lyrion_volume_t v, int current)
{
    return current == v.expected && current > v.own ? v.own : LYRION_VOLUME_NONE;
}
