// The character picker: the knob turns through a-z, 0-9, space, delete and OK,
// a push takes the one shown. A value: the functions return a changed copy.
// Plain C, tested on the host.
#pragma once

#include <stdbool.h>

#include "browse_store.h"

// The characters a user can type; a longer text that was given can be deleted.
#define AKA_BROWSE_PICKER_CHARS 32

#define AKA_BROWSE_PICK_SPACE 36
#define AKA_BROWSE_PICK_DELETE 37
#define AKA_BROWSE_PICK_OK 38
#define AKA_BROWSE_PICK_COUNT 39

typedef struct {
    char text[AKA_BROWSE_NAME_BYTES]; // UTF-8
    int at;                           // the choice shown
} aka_browse_picker_t;

// Starts on OK, one step before "a".
aka_browse_picker_t aka_browse_picker_init(const char *text);
// The choices go round in both directions.
aka_browse_picker_t aka_browse_picker_turn(aka_browse_picker_t picker, int steps);
// Takes the choice shown; `submit` is set if it was OK.
aka_browse_picker_t aka_browse_picker_push(aka_browse_picker_t picker, bool *submit);
// What a choice is called: "a", "7", "_" (space), "DEL", "OK".
const char *aka_browse_picker_label(int at);
