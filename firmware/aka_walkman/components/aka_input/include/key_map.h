// The default key map, fixed at compile time: what each control does, and the
// name it has on the console. Screens read it; aka_input itself only uses the
// names and the repeat flag.
#pragma once

#include <stdbool.h>

#include "aka_events.h"

#define AKA_KEY_COUNT (AKA_KEY_ENC + 1)

typedef enum {
    AKA_ACTION_NONE,
    AKA_ACTION_PLAY_PAUSE,
    AKA_ACTION_PREVIOUS,
    AKA_ACTION_NEXT,
    AKA_ACTION_MENU_BACK,
    AKA_ACTION_SOURCE_PICKER,
    AKA_ACTION_SELECT,
    AKA_ACTION_VOLUME_SCROLL,
} aka_action_t;

typedef struct {
    const char *name;    // console name
    aka_action_t press;  // the key, or the encoder push
    aka_action_t rotate; // the encoder only
    bool scroll_repeat;  // sends repeat events while held, to scroll lists
} aka_key_map_entry_t;

// Indexed by aka_key_id_t. The MX ids stand for functions: MX1 is the bottom
// left key (SW1), MX2 top left (SW3), MX3 top right (SW4), MX4 bottom right
// (SW2). SW5 is the tactile button; holding MX4 is the lock.
static const aka_key_map_entry_t AKA_KEY_MAP[AKA_KEY_COUNT] = {
    [AKA_KEY_MX1] = {.name = "mx1", .press = AKA_ACTION_PLAY_PAUSE},
    [AKA_KEY_MX2] = {.name = "mx2", .press = AKA_ACTION_PREVIOUS, .scroll_repeat = true},
    [AKA_KEY_MX3] = {.name = "mx3", .press = AKA_ACTION_NEXT, .scroll_repeat = true},
    [AKA_KEY_MX4] = {.name = "mx4", .press = AKA_ACTION_MENU_BACK},
    [AKA_KEY_SRC] = {.name = "src", .press = AKA_ACTION_SOURCE_PICKER},
    [AKA_KEY_ENC] = {.name = "enc", .press = AKA_ACTION_SELECT, .rotate = AKA_ACTION_VOLUME_SCROLL},
};
