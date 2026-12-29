// Text in its place, scrolling as the player's marquee does: a pause, a pixel a
// step, a pause, again. Its own, not the kit's, because this screen says how
// often it is drawn again. UI task only. Plain C, tested on the host.
#include "aka_np_priv.h"
#include "aka_ui_widgets.h"

#define PAUSE_MS 1000u
#define STEP_MS 100u // per pixel
#define SECOND_MS 1000u
// Room above and below the line for the marks, inside the clip area.
#define MINI_CLIP_ABOVE 2
#define MINI_CLIP_HEIGHT 8
#define BOLD_CLIP_ABOVE 3
#define BOLD_CLIP_HEIGHT 12

typedef struct {
    uint32_t text; // hash of what scrolls there, 0: nothing yet
    uint32_t start_ms;
} line_t;

static line_t lines[AKA_NP_LINE_COUNT];
static aka_np_pace_t pace;

void aka_np_text_restart(void)
{
    for (int i = 0; i < AKA_NP_LINE_COUNT; i++) {
        lines[i] = (line_t){0};
    }
}

void aka_np_text_pace(aka_np_pace_t chosen)
{
    pace = chosen;
}

// FNV-1a; never 0, which marks a free line.
static uint32_t hash_of(const char *text, int box)
{
    uint32_t hash = 2166136261u ^ (uint32_t)box;
    for (; *text != '\0'; text++) {
        hash = (hash ^ (uint8_t)*text) * 16777619u;
    }
    return hash | 1u;
}

// Asks for the next picture, `step_ms` from now being the next pixel.
static void again(uint32_t step_ms)
{
    if (pace == AKA_NP_PACE_SMOOTH) {
        aka_ui_redraw_in(step_ms);
    } else if (pace == AKA_NP_PACE_SECOND) {
        aka_ui_redraw_in(SECOND_MS);
    }
}

int aka_np_scroll(aka_np_line_t line, const char *text, int width, int box)
{
    if (width <= box || box <= 0) {
        return 0;
    }
    const uint32_t now = aka_ui_now_ms();
    const uint32_t hash = hash_of(text, box);
    if (lines[line].text != hash) {
        lines[line] = (line_t){.text = hash, .start_ms = now};
    }
    const uint32_t distance = (uint32_t)(width - box);
    const uint32_t end_at = PAUSE_MS + distance * STEP_MS;
    const uint32_t at = (now - lines[line].start_ms) % (end_at + PAUSE_MS);
    if (at < PAUSE_MS) {
        again(PAUSE_MS + STEP_MS - at);
        return 0;
    }
    if (at >= end_at) {
        again(end_at + PAUSE_MS - at);
        return (int)distance;
    }
    again(STEP_MS - (at - PAUSE_MS) % STEP_MS);
    return (int)((at - PAUSE_MS) / STEP_MS);
}

void aka_np_mini_in(aka_np_line_t line, const char *text, int x, int y, int box, aka_ink_t ink)
{
    if (box <= 0) {
        return;
    }
    const aka_area_t before =
        aka_type_clip((aka_area_t){x, y - MINI_CLIP_ABOVE, box, MINI_CLIP_HEIGHT});
    const int offset = aka_np_scroll(line, text, aka_type_mini_width(text), box);
    aka_type_mini(text, x - offset, y, ink);
    (void)aka_type_clip(before);
}

void aka_np_bold_in(aka_np_line_t line, const char *text, int x, int y, int box, aka_ink_t ink)
{
    if (box <= 0) {
        return;
    }
    const aka_area_t before =
        aka_type_clip((aka_area_t){x, y - BOLD_CLIP_ABOVE, box, BOLD_CLIP_HEIGHT});
    const int offset = aka_np_scroll(line, text, aka_type_bold_width(text), box);
    aka_type_bold(text, x - offset, y, ink);
    (void)aka_type_clip(before);
}

void aka_np_mini_right(const char *text, int right, int y, aka_ink_t ink)
{
    aka_type_mini(text, right - aka_type_mini_width(text), y, ink);
}
