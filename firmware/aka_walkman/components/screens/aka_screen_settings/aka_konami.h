// The Konami code on this player's controls: up up down down left right left
// right B A. Up and down are knob notches (either direction may come first),
// left and right are MX2 and MX3, B is MX1 and A the knob push.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_events.h"

// Start with {0}.
typedef struct {
    uint8_t matched; // steps of the code entered so far
    int8_t up;       // the sign of the knob's first direction
} aka_konami_t;

// Returns the state after a key event. Only presses, pushes and knob notches
// count; a wrong one starts over.
aka_konami_t aka_konami_key(aka_konami_t state, const aka_event_key_t *key);
bool aka_konami_done(aka_konami_t state);
