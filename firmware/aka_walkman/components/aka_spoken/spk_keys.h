// MX2 and MX3 while a spoken file plays: short is back 15 s and forward 30 s,
// long is the previous and next chapter. Plain C, tested on the host.
//
// A screen that changes tracks with these keys does it through
// aka_session_cmd(), and so does this component learn that they are not
// scrolling a list: the command is caught, and becomes a skip or a chapter step
// by how the key was pressed. A command with no key behind it (a remote) is a
// skip.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_events.h"

#define SPK_KEYS_LATE_MS 300 // a command this long after the release is its own

typedef enum {
    SPK_DO_NOTHING,
    SPK_DO_BACK,
    SPK_DO_FORWARD,
    SPK_DO_CHAPTER_PREV,
    SPK_DO_CHAPTER_NEXT,
} spk_do_t;

typedef struct {
    bool down;
    bool longed;  // held long enough for the chapter step
    bool wanted;  // a command came while it was held short
    bool done;    // this press has had its effect
    uint32_t released_ms;
    bool released;
} spk_key_t;

typedef struct {
    spk_key_t prev; // MX2
    spk_key_t next; // MX3
} spk_keys_t;

// A key event. `*act` is what to do now.
spk_keys_t spk_keys_event(spk_keys_t keys, const aka_event_key_t *event, uint32_t now_ms,
                          spk_do_t *act);
// The command "next" (or previous) while a spoken file plays.
spk_keys_t spk_keys_command(spk_keys_t keys, bool next, uint32_t now_ms, spk_do_t *act);
