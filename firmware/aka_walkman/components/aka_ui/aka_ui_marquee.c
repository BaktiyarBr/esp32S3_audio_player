// Scrolling text: pause at the start, 1 px per step, pause at the end, again.
#include "aka_ui_priv.h"

aka_marquee_step_t aka_marquee_at(int text_width, int box_width, uint32_t elapsed_ms)
{
    if (text_width <= box_width) {
        return (aka_marquee_step_t){.offset = 0, .next_ms = AKA_UI_NO_DEADLINE};
    }
    const uint32_t distance = (uint32_t)(text_width - box_width);
    const uint32_t scroll_ms = distance * AKA_UI_MARQUEE_STEP_MS;
    const uint32_t end_at = AKA_UI_MARQUEE_PAUSE_MS + scroll_ms;
    const uint32_t cycle = end_at + AKA_UI_MARQUEE_PAUSE_MS;
    const uint32_t at = elapsed_ms % cycle;

    if (at < AKA_UI_MARQUEE_PAUSE_MS) {
        // The first pixel moves one step after the pause.
        return (aka_marquee_step_t){
            .offset = 0, .next_ms = AKA_UI_MARQUEE_PAUSE_MS + AKA_UI_MARQUEE_STEP_MS - at};
    }
    if (at >= end_at) {
        return (aka_marquee_step_t){.offset = (int)distance, .next_ms = cycle - at};
    }
    const uint32_t scrolled = at - AKA_UI_MARQUEE_PAUSE_MS;
    return (aka_marquee_step_t){.offset = (int)(scrolled / AKA_UI_MARQUEE_STEP_MS),
                                .next_ms = AKA_UI_MARQUEE_STEP_MS
                                           - scrolled % AKA_UI_MARQUEE_STEP_MS};
}
