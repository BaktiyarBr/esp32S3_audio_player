// The charge and the update as something that runs, as `progress` in
// design/lcd/looks.js. Cassette's is the tape of the constant tables, not the
// kit's, whose reels are worked out while drawing; Loud type's is the kit's.
// UI task only. Plain C, tested on the host.
#include <stdio.h>

#include "aka_extra_priv.h"
#include "aka_look.h"
#include "aka_tape.h"

#define PERCENT_FULL 100
#define NUMBER_BYTES 8
#define NUMBER_Y 41
#define NUMBER_BOX_X 2
#define NUMBER_BOX 80
// Room above and below the title for the marks, inside the clip area.
#define TITLE_CLIP_ABOVE 3
#define TITLE_CLIP_HEIGHT 12
#define PAUSE_MS 1000u // of a title too long for the label, at both ends
#define STEP_MS 100u   // per pixel

// How far a title `width` wide is scrolled `ms` after it was first shown: a
// pause, a pixel a step, a pause, again.
static int scrolled(int width, uint32_t ms, bool moves)
{
    if (width <= AKA_TAPE_LABEL_WIDTH || !moves) {
        return 0;
    }
    const uint32_t distance = (uint32_t)(width - AKA_TAPE_LABEL_WIDTH);
    const uint32_t end_at = PAUSE_MS + distance * STEP_MS;
    const uint32_t at = ms % (end_at + PAUSE_MS);
    if (at < PAUSE_MS) {
        return 0;
    }
    return at < end_at ? (int)((at - PAUSE_MS) / STEP_MS) : (int)distance;
}

static void draw_cassette(const char *title, const char *hint, int percent, uint32_t since_ms)
{
    const bool moves = aka_ui_may_move();
    const uint32_t ms = moves ? aka_extra_port_now_ms() - since_ms : 0;
    if (moves) {
        aka_ui_redraw_in(AKA_EXTRA_FRAME_MS);
    }
    aka_tape_draw(percent * (AKA_TAPE_WHOLE / PERCENT_FULL), ms);

    const aka_area_t before = aka_type_clip((aka_area_t){AKA_TAPE_LABEL_X,
                                                         AKA_TAPE_TITLE_Y - TITLE_CLIP_ABOVE,
                                                         AKA_TAPE_LABEL_WIDTH, TITLE_CLIP_HEIGHT});
    const int offset = scrolled(aka_type_bold_width(title), ms, moves);
    aka_type_bold(title, AKA_TAPE_LABEL_X - offset, AKA_TAPE_TITLE_Y, AKA_INK_DARK);
    (void)aka_type_clip((aka_area_t){AKA_TAPE_LABEL_X, AKA_TAPE_HINT_Y, AKA_TAPE_LABEL_WIDTH,
                                     AKA_TYPE_MINI_HEIGHT});
    aka_type_mini(hint, AKA_TAPE_LABEL_X, AKA_TAPE_HINT_Y, AKA_INK_DARK);
    (void)aka_type_clip(before);

    char number[NUMBER_BYTES];
    snprintf(number, sizeof(number), "%d%%", percent);
    const int width = aka_type_mini_width(number);
    aka_type_mini(number, NUMBER_BOX_X + (NUMBER_BOX - width + 1) / 2, NUMBER_Y, AKA_INK_CLEAR);
}

void aka_extra_progress_draw(const char *title, const char *hint, int percent, uint32_t since_ms)
{
    percent = percent < 0 ? 0 : (percent > PERCENT_FULL ? PERCENT_FULL : percent);
    aka_type_no_clip();
    if (aka_look() == AKA_LOOK_LOUD) {
        aka_look_progress(title, hint, percent);
    } else {
        draw_cassette(title, hint, percent, since_ms);
    }
}
