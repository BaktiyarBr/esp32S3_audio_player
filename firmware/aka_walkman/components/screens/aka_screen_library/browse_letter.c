// Letter mode: a fast spin of the knob in a long alphabetical list jumps from
// letter to letter, and the letter fills the screen until the knob rests.
#include <string.h>

#include "browse_view.h"

// A step is one event of the knob, a click of it, however many rows a fast turn
// makes that count: in letter mode one click is one letter. To be tuned by feel.
#define START_STEPS 4     // one way
#define START_MS 250      // within this long
#define END_MS 600        // without a step
#define ENTRIES_MIN 12    // of a list with letters
// The knob sends its push when it is let go. One that began while the letter was
// still there can arrive after it, and must not open the row.
#define PUSH_LATE_MS 250 // a click: shorter than it takes to see the list and push
#define HOLD_MS 700      // a long push is held at least this long (aka_input)

static struct {
    uint32_t times[START_STEPS - 1]; // of the last steps one way, the oldest first
    int seen;                        // how many of those
    bool down;                       // which way they went
    bool on;
    uint32_t step_ms; // of the last step in letter mode
    char letter[AKA_LIBRARY_LETTER_BYTES];
} jump;

void aka_browse_letter_reset(void)
{
    memset(&jump, 0, sizeof(jump));
}

static bool alphabetical(const aka_browse_level_t *level)
{
    if (level->type != AKA_BROWSE_LIST || level->list.count < ENTRIES_MIN) {
        return false;
    }
    switch (level->kind) {
    case AKA_BROWSE_ARTISTS:
    case AKA_BROWSE_ALBUMS:
    case AKA_BROWSE_ARTIST_ALBUMS:
    case AKA_BROWSE_TRACKS: // in the order of their albums
    case AKA_BROWSE_GENRES: return true;
    default: return false;
    }
}

// Remembers a step; true if it is the one that makes the turn a fast spin.
static bool spun(bool down, uint32_t now)
{
    if (down != jump.down) {
        jump.seen = 0;
        jump.down = down;
    }
    if (jump.seen == START_STEPS - 1) {
        if (now - jump.times[0] <= START_MS) {
            return true;
        }
        jump.seen--;
        memmove(&jump.times[0], &jump.times[1], (size_t)jump.seen * sizeof(jump.times[0]));
    }
    jump.times[jump.seen++] = now;
    return false;
}

// Chooses the first row of the letter `step` letters on, and keeps the letter.
static bool go_to_letter(aka_browse_level_t *level, int step)
{
    const aka_browse_query_t query = aka_browse_query_of(level);
    aka_library_letter_t found;
    if (aka_browse_letter_of(&query, (size_t)level->list.selected, step, &found) != ESP_OK) {
        return false; // no library any more: the knob moves by rows
    }
    level->list = aka_list_scroll(level->list, (int)found.index - level->list.selected);
    memcpy(jump.letter, found.letter, sizeof(jump.letter));
    return true;
}

static bool running(uint32_t now)
{
    return jump.on && now - jump.step_ms < END_MS;
}

bool aka_browse_letter_step(aka_browse_level_t *level, int steps)
{
    const uint32_t now = aka_ui_now_ms();
    if (running(now)) {
        jump.step_ms = now;
        return go_to_letter(level, steps > 0 ? 1 : -1);
    }
    if (jump.on) {
        aka_browse_letter_reset(); // it has ended: a new spin starts from nothing
    }
    // The step that starts the mode shows where one is, and moves nothing yet.
    if (!alphabetical(level) || !spun(steps > 0, now) || !go_to_letter(level, 0)) {
        return false;
    }
    jump.on = true;
    jump.step_ms = now;
    return true;
}

const char *aka_browse_letter_shown(uint32_t *left_ms)
{
    const uint32_t now = aka_ui_now_ms();
    if (!running(now)) {
        return NULL;
    }
    *left_ms = END_MS - (now - jump.step_ms);
    return jump.letter;
}

bool aka_browse_letter_end(bool held)
{
    const uint32_t late_ms = held ? HOLD_MS : PUSH_LATE_MS;
    const bool was = jump.on && aka_ui_now_ms() - jump.step_ms < END_MS + late_ms;
    aka_browse_letter_reset();
    return was;
}
