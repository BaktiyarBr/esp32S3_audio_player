// Key ladders, debounce and event timing. Plain C, tested on the host.
#include "aka_input_priv.h"
#include "aka_power.h"

// Thousandths of the supply. With a 10 k pull-up: both keys 410, the first
// (11 k) 520, the second (18 k) 640, none 1000.
#define BOTH_BELOW 460
#define FIRST_BELOW 580
#define SECOND_BELOW 820

#define FIRST_KEY 1u
#define SECOND_KEY 2u

uint8_t aka_input_ladder_decode(int permille)
{
    if (permille < BOTH_BELOW) {
        return FIRST_KEY | SECOND_KEY;
    }
    if (permille < FIRST_BELOW) {
        return FIRST_KEY;
    }
    return permille < SECOND_BELOW ? SECOND_KEY : 0;
}

aka_input_debounce_t aka_input_debounce(aka_input_debounce_t state, uint8_t sample)
{
    return (aka_input_debounce_t){
        .candidate = sample,
        .stable = sample == state.candidate ? sample : state.stable,
    };
}

static void add(aka_input_key_step_t *step, aka_key_action_t action)
{
    step->actions[step->count++] = action;
}

static aka_input_key_step_t press(aka_input_key_t key, uint32_t now_ms)
{
    const bool second = key.double_armed && now_ms - key.down_ms <= AKA_INPUT_DOUBLE_MS;
    aka_input_key_step_t step = {
        .key =
            {
                .down = true,
                .double_armed = !second, // a third press is not a second double
                .down_ms = now_ms,
                .repeat_ms = now_ms + AKA_INPUT_REPEAT_DELAY_MS,
            },
    };
    add(&step, AKA_KEY_PRESS);
    if (second) {
        add(&step, AKA_KEY_DOUBLE);
    }
    return step;
}

static aka_input_key_step_t hold(aka_input_key_t key, bool repeats, uint32_t now_ms)
{
    aka_input_key_step_t step = {.key = key};
    if (!key.long_sent && now_ms - key.down_ms >= AKA_INPUT_LONG_MS) {
        step.key.long_sent = true;
        add(&step, AKA_KEY_LONG);
    }
    if (repeats && (int32_t)(now_ms - key.repeat_ms) >= 0) {
        step.key.repeat_ms = key.repeat_ms + AKA_INPUT_REPEAT_PERIOD_MS;
        // After a stall, carry on from now instead of catching up in a burst.
        if ((int32_t)(now_ms - step.key.repeat_ms) >= 0) {
            step.key.repeat_ms = now_ms + AKA_INPUT_REPEAT_PERIOD_MS;
        }
        add(&step, AKA_KEY_REPEAT);
    }
    return step;
}

aka_input_key_step_t aka_input_key_update(aka_input_key_t key, bool down, bool repeats,
                                          uint32_t now_ms)
{
    if (down) {
        return key.down ? hold(key, repeats, now_ms) : press(key, now_ms);
    }
    aka_input_key_step_t step = {.key = key};
    // An old press must not pair with a new one when the clock wraps.
    step.key.double_armed = key.double_armed && now_ms - key.down_ms <= AKA_INPUT_DOUBLE_MS;
    if (key.down) {
        step.key.down = false;
        add(&step, AKA_KEY_RELEASE);
    }
    return step;
}

bool aka_input_push_action(uint32_t hold_ms, aka_key_action_t *action)
{
    if (hold_ms >= AKA_POWER_HOLD_OFF_MS) {
        return false;
    }
    *action = hold_ms < AKA_INPUT_LONG_MS ? AKA_KEY_PUSH : AKA_KEY_LONG;
    return true;
}
