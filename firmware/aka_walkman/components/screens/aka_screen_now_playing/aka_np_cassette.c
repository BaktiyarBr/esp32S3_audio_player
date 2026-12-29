// Cassette's pictures of the screen "now", as `tape` in design/lcd/looks.js
// draws them: the tape, the card in its case, the mixer fader. UI task only.
// Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_np_priv.h"
#include "aka_power.h"
#include "aka_tape.h"

#define MS_PER_S 1000u
#define PERCENT_FULL 100
#define PART_BYTES AKA_SESSION_FORMAT_MAX
#define NUMBER_BYTES 16
#define TIMES_Y 41
#define BATTERY_FILL 10 // rows of a full battery beside the window
#define CARD_TEXT_X 40
#define CARD_TEXT_WIDTH 40
#define CARD_LINE_PITCH 9

// The battery that stands left of the window.
static void standing_battery(int percent)
{
    const int rows = percent == AKA_SOC_UNKNOWN
                         ? 0
                         : (percent * BATTERY_FILL + PERCENT_FULL - 1) / PERCENT_FULL;
    aka_type_rect(5, 22, 3, 1, AKA_INK_CLEAR);
    aka_type_box(3, 23, 7, 14, AKA_INK_CLEAR);
    aka_type_rect(4, 24, 5, 12, AKA_INK_DARK);
    aka_type_rect(5, 35 - rows, 3, rows, AKA_INK_CLEAR);
}

// The time gone, the time left, and between them the state and the format.
static void times(const aka_np_view_t *view, bool hidden)
{
    const uint32_t position = view->session.position_ms;
    const uint32_t duration = view->session.duration_ms;
    char gone[AKA_NP_TIME_BYTES];
    aka_np_time(gone, sizeof(gone), position / MS_PER_S);
    char left[AKA_NP_TIME_BYTES + 1] = "LIVE";
    if (duration > 0) {
        left[0] = '-';
        aka_np_time(left + 1, sizeof(left) - 1,
                    duration > position ? (duration - position) / MS_PER_S : 0);
    }
    if (!hidden) {
        aka_type_mini(gone, 4, TIMES_Y, AKA_INK_CLEAR);
        aka_np_mini_right(left, 81, TIMES_Y, AKA_INK_CLEAR);
    }
    char codec[PART_BYTES];
    char bits[PART_BYTES];
    aka_np_split_badge(view->badge, codec, bits, PART_BYTES);
    const char *format = bits[0] != '\0' ? bits : codec;
    const int width = aka_type_mini_width(format) + 6;
    // In the middle of what the two times leave, halves to the right.
    const int x = (4 + aka_type_mini_width(gone) + 81 - aka_type_mini_width(left) - width + 1) / 2;
    aka_np_transport(view->session.state == AKA_SESSION_PLAYING, x, TIMES_Y, AKA_INK_CLEAR);
    aka_type_mini(format, x + 6, TIMES_Y, AKA_INK_CLEAR);
}

// How far the tape has run; half way where the length is not known.
static int tape_done(const aka_np_view_t *view)
{
    const uint32_t duration = view->session.duration_ms;
    if (duration == 0) {
        return AKA_TAPE_WHOLE / 2;
    }
    const uint32_t position = view->session.position_ms;
    return (int)((uint64_t)(position < duration ? position : duration) * AKA_TAPE_WHOLE / duration);
}

void aka_np_cassette_now(const aka_np_view_t *view, const aka_np_frame_t *frame)
{
    aka_tape_draw(tape_done(view), frame->reel_ms);
    aka_np_bold_in(AKA_NP_LINE_TITLE, view->title, AKA_TAPE_LABEL_X, AKA_TAPE_TITLE_Y,
                   AKA_TAPE_LABEL_WIDTH, AKA_INK_DARK);
    aka_np_mini_in(AKA_NP_LINE_ARTIST, view->artist, AKA_TAPE_LABEL_X, AKA_TAPE_HINT_Y,
                   AKA_TAPE_LABEL_WIDTH, AKA_INK_DARK);
    if (!frame->low_hides) {
        standing_battery(view->battery_percent);
    }
    aka_np_mark(aka_np_source_mark(view->session.source), 75, 22, AKA_INK_CLEAR);
    const aka_np_mark_t lower = view->locked      ? AKA_NP_MARK_LOCK
                                : view->bluetooth ? AKA_NP_MARK_BLUETOOTH
                                                  : AKA_NP_MARK_NONE;
    aka_np_mark(lower, 75, 31, AKA_INK_CLEAR);
    times(view, frame->times_hide);
}

void aka_np_cassette_card(const aka_np_view_t *view)
{
    aka_type_rect(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT, AKA_INK_CLEAR);
    aka_type_box(0, 0, 84, 48, AKA_INK_DARK);
    aka_type_box(2, 2, 80, 44, AKA_INK_CLEAR);
    aka_np_cover(view->cover, 4, 4);
    aka_type_rect(37, 2, 1, 44, AKA_INK_DARK);
    const char *const texts[] = {view->title, view->artist, view->album};
    for (int i = 0; i < 3; i++) {
        aka_np_mini_in(AKA_NP_LINE_TITLE + i, texts[i], CARD_TEXT_X, 6 + i * CARD_LINE_PITCH,
                       CARD_TEXT_WIDTH, AKA_INK_DARK);
    }
    char codec[PART_BYTES];
    char bits[PART_BYTES];
    aka_np_split_badge(view->badge, codec, bits, PART_BYTES);
    aka_type_mini(codec, CARD_TEXT_X, 32, AKA_INK_DARK);
    aka_type_mini(bits, CARD_TEXT_X, 39, AKA_INK_DARK);
    char percent[NUMBER_BYTES] = "--%";
    if (view->battery_percent != AKA_SOC_UNKNOWN) {
        snprintf(percent, sizeof(percent), "%d%%", view->battery_percent);
    }
    aka_type_mini(percent, 4, 39, AKA_INK_DARK);
    aka_np_battery_lying(21, 39, view->battery_percent, AKA_INK_DARK);
}

void aka_np_cassette_volume(int volume)
{
    aka_type_rect(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT, AKA_INK_CLEAR);
    char text[NUMBER_BYTES];
    snprintf(text, sizeof(text), "%d", volume);
    const int width = (int)strlen(text) * 22;
    const aka_stretch_t how = {.max = 3};
    aka_type_stretch(text, 42 - width / 2, 2, width, 22, AKA_INK_DARK, &how);
    for (int i = 0; i <= 10; i++) { // every 7.2 pixels, every fifth one longer
        aka_type_rect((60 + i * 72 + 5) / 10, 28, 1, i % 5 != 0 ? 2 : 4, AKA_INK_DARK);
    }
    const int x = (600 + volume * 72 + 50) / 100;
    aka_type_rect(4, 38, 76, 2, AKA_INK_DARK);
    aka_type_shade(4, 36, x > 4 ? x - 4 : 0, 6, 8, AKA_INK_DARK);
    aka_type_box(x - 6, 32, 13, 15, AKA_INK_CLEAR);
    aka_type_box(x - 5, 33, 11, 13, AKA_INK_DARK);
    aka_type_rect(x, 34, 1, 11, AKA_INK_CLEAR);
    aka_type_rect(x - 3, 35, 1, 9, AKA_INK_CLEAR);
    aka_type_rect(x + 3, 35, 1, 9, AKA_INK_CLEAR);
}
