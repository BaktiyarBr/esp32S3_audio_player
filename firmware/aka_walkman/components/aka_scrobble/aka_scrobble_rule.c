#include "aka_scrobble_rule.h"

#define MIN_LENGTH_MS 30000
#define ENOUGH_MS (4 * 60 * 1000)
#define FAST_MS 5000
// A step comes at least every second while a track plays. A longer gap is a
// sleep or a stall, of which this much counts.
#define STEP_MAX_MS 2000

aka_scrobble_play_t aka_scrobble_play_start(uint32_t duration_ms, int64_t now_ms)
{
    return (aka_scrobble_play_t){
        .active = true, .duration_ms = duration_ms, .last_ms = now_ms};
}

// The played time that records it, or 0 for a track that is too short.
static uint32_t needed_ms(uint32_t duration_ms, bool fast)
{
    const uint32_t shortest = fast ? FAST_MS : MIN_LENGTH_MS;
    const uint32_t enough = fast ? FAST_MS : ENOUGH_MS;
    if (duration_ms == 0) {
        return enough; // the length is not known
    }
    if (duration_ms <= shortest) {
        return 0;
    }
    const uint32_t half = duration_ms / 2;
    return fast || half > enough ? enough : half;
}

bool aka_scrobble_play_step(aka_scrobble_play_t *play, bool playing_now, int64_t now_ms,
                            bool fast)
{
    if (!play->active) {
        return false;
    }
    const int64_t passed = now_ms - play->last_ms;
    if (play->playing && passed > 0) {
        play->played_ms += passed < STEP_MAX_MS ? (uint32_t)passed : STEP_MAX_MS;
    }
    play->playing = playing_now;
    play->last_ms = now_ms;
    const uint32_t needed = needed_ms(play->duration_ms, fast);
    if (play->recorded || needed == 0 || play->played_ms < needed) {
        return false;
    }
    play->recorded = true;
    return true;
}

aka_scrobble_plan_t aka_scrobble_plan(const aka_scrobble_facts_t *facts, int64_t *periodic_ms)
{
    const bool periodic = facts->now_ms >= *periodic_ms;
    if (periodic) {
        *periodic_ms = facts->now_ms + AKA_SCROBBLE_PERIOD_MS;
    }
    aka_scrobble_plan_t plan = {0};
    const unsigned services = facts->forced ? facts->configured : facts->ready;
    const bool due = facts->forced || facts->triggered || facts->retry_due || periodic;
    if (!facts->queued || services == 0 || !due) {
        return plan;
    }
    if (facts->wifi_up) {
        plan.services = services;
    } else if (facts->forced
               || (facts->local_mode && facts->may_wake && (periodic || facts->retry_due))) {
        plan.services = services;
        plan.acquire = true;
    }
    return plan;
}
