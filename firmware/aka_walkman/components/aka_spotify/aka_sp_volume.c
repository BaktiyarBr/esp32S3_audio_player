#include "aka_sp_volume.h"

#define LEVEL_MAX 100
#define WIRE_FULL 65535u

static int clamped(int level)
{
    return level < 0 ? 0 : level > LEVEL_MAX ? LEVEL_MAX : level;
}

void aka_sp_volume_start(aka_sp_volume_t *v, int level)
{
    const int at = clamped(level);
    *v = (aka_sp_volume_t){.user = at, .wanted = at, .applied = at};
}

int aka_sp_volume_remote(aka_sp_volume_t *v, int level)
{
    v->wanted = clamped(level);
    if (v->wanted >= v->applied) {
        return -1; // louder comes step by step
    }
    v->applied = v->wanted;
    return v->applied;
}

int aka_sp_volume_step(aka_sp_volume_t *v, int actual, bool heard, uint32_t now_ms)
{
    if (clamped(actual) != v->applied) {
        // Set on the player: it counts from now on.
        aka_sp_volume_start(v, actual);
        v->stepped_ms = now_ms;
        return -1;
    }
    if (!heard || v->wanted <= v->applied) {
        v->stepped_ms = now_ms; // no saving up for a jump
        return -1;
    }
    if (now_ms - v->stepped_ms < AKA_SP_VOLUME_STEP_MS) {
        return -1;
    }
    v->stepped_ms = now_ms;
    v->applied++;
    return v->applied;
}

void aka_sp_volume_sync(aka_sp_volume_t *v, int actual)
{
    if (clamped(actual) != v->applied) {
        aka_sp_volume_start(v, actual);
    }
}

void aka_sp_volume_got(aka_sp_volume_t *v, int got)
{
    if (clamped(got) < v->applied) {
        v->applied = v->wanted = clamped(got);
    }
}

int aka_sp_volume_shown(const aka_sp_volume_t *v)
{
    return v->wanted;
}

int aka_sp_volume_user(const aka_sp_volume_t *v)
{
    return v->user;
}

uint32_t aka_sp_volume_to_wire(int level)
{
    return ((uint32_t)clamped(level) * WIRE_FULL + LEVEL_MAX / 2) / LEVEL_MAX;
}

int aka_sp_volume_from_wire(uint32_t wire)
{
    const uint32_t at = wire > WIRE_FULL ? WIRE_FULL : wire;
    return (int)((at * LEVEL_MAX + WIRE_FULL / 2) / WIRE_FULL);
}
