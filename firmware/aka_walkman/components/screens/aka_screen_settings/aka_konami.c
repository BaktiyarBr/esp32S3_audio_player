// See aka_konami.h. Plain C, tested on the host.
#include "aka_konami.h"

#include <stddef.h>

typedef enum { STEP_NONE, STEP_UP, STEP_DOWN, STEP_LEFT, STEP_RIGHT, STEP_B, STEP_A,
               STEP_WRONG } step_t;

static const step_t CODE[] = {STEP_UP,   STEP_UP,    STEP_DOWN, STEP_DOWN,  STEP_LEFT,
                              STEP_RIGHT, STEP_LEFT, STEP_RIGHT, STEP_B,    STEP_A};
#define CODE_STEPS (sizeof(CODE) / sizeof(CODE[0]))
#define AFTER_UPS 2
#define AFTER_DOWNS 4

static int8_t direction(const aka_event_key_t *key)
{
    return key->value > 0 ? 1 : -1;
}

static step_t step_of(aka_konami_t state, const aka_event_key_t *key)
{
    if (key->key == AKA_KEY_ENC && key->action == AKA_KEY_ROTATE && key->value != 0) {
        return state.matched == 0 || direction(key) == state.up ? STEP_UP : STEP_DOWN;
    }
    if (key->key == AKA_KEY_ENC && key->action == AKA_KEY_PUSH) {
        return STEP_A;
    }
    if (key->action != AKA_KEY_PRESS) {
        return STEP_NONE;
    }
    switch (key->key) {
    case AKA_KEY_MX1:
        return STEP_B;
    case AKA_KEY_MX2:
        return STEP_LEFT;
    case AKA_KEY_MX3:
        return STEP_RIGHT;
    default:
        return STEP_WRONG; // SRC and MX4 are not in the code
    }
}

// The knob easily turns a notch too far; more than two are as good as two.
static bool extra_notch(aka_konami_t state, step_t step)
{
    return (state.matched == AFTER_UPS && step == STEP_UP) ||
           (state.matched == AFTER_DOWNS && step == STEP_DOWN);
}

aka_konami_t aka_konami_key(aka_konami_t state, const aka_event_key_t *key)
{
    const step_t step = step_of(state, key);
    if (step == STEP_NONE || aka_konami_done(state)) {
        return state;
    }
    const bool notch = step == STEP_UP || step == STEP_DOWN;
    if (step == CODE[state.matched]) {
        return (aka_konami_t){.matched = (uint8_t)(state.matched + 1),
                              .up = state.matched == 0 ? direction(key) : state.up};
    }
    if (extra_notch(state, step)) {
        return state;
    }
    // Back after the second two: those and this one begin a try the other way.
    if (state.matched == AFTER_DOWNS && step == STEP_UP) {
        return (aka_konami_t){.matched = AFTER_UPS + 1, .up = (int8_t)-direction(key)};
    }
    // A wrong notch is the first one of a new try.
    return notch ? (aka_konami_t){.matched = 1, .up = direction(key)} : (aka_konami_t){0};
}

bool aka_konami_done(aka_konami_t state)
{
    return state.matched >= CODE_STEPS;
}
