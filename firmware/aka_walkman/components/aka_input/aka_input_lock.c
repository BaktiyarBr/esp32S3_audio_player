// The button lock: holding MX4 locks and unlocks. Plain C, tested on the host.
#include "aka_input_priv.h"

#define LOCK_KEY AKA_KEY_MX4

aka_input_lock_step_t aka_input_lock_filter(aka_input_lock_t lock, aka_event_key_t event,
                                            bool injected)
{
    const uint8_t bit = (uint8_t)(1u << event.key);
    aka_input_lock_step_t step = {.lock = lock, .verdict = AKA_INPUT_DELIVER};

    // The lock gesture always gets through.
    if (event.key == LOCK_KEY && event.action == AKA_KEY_LONG) {
        step.lock.locked = !lock.locked;
        step.toggled = true;
        return step;
    }
    if (lock.locked) {
        step.verdict = AKA_INPUT_DROP;
        if (event.action == AKA_KEY_PRESS && !injected) {
            step.lock.muted = lock.muted | bit;
        }
        return step;
    }
    if (injected) {
        return step;
    }
    // A key still held from the locked time must not act on release.
    if (event.action == AKA_KEY_PRESS) {
        step.lock.muted = lock.muted & (uint8_t)~bit;
    } else if (lock.muted & bit) {
        step.verdict = AKA_INPUT_SWALLOW;
    }
    return step;
}
