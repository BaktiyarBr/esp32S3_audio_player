// Loud type's pictures of the screen "now", as `type` in design/lcd/looks.js
// draws them: the title fills the screen, which turns dark as the song plays.
// UI task only. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_np_priv.h"
#include "aka_power.h"

#define MS_PER_S 1000u
#define PART_BYTES AKA_SESSION_FORMAT_MAX
#define LINE_BYTES (3 * AKA_SESSION_TEXT_MAX + 8) // three texts and what joins them
#define NUMBER_BYTES 16
#define BOTTOM_Y 42
#define LIVE_WIDTH 15 // of "LIVE" in mini type

// The bottom line: the artist and the format take turns, if there are both.
static void bottom_text(const aka_np_view_t *view, bool facts, char *out, size_t size)
{
    char codec[PART_BYTES];
    char bits[PART_BYTES];
    aka_np_split_badge(view->badge, codec, bits, PART_BYTES);
    const bool format = view->badge[0] != '\0' && (facts || view->artist[0] == '\0');
    if (!format) {
        snprintf(out, size, "%s", view->artist);
        return;
    }
    snprintf(out, size, "%s%s%s", codec, codec[0] != '\0' && bits[0] != '\0' ? " " : "", bits);
}

static void time_left(const aka_np_view_t *view, char out[AKA_NP_TIME_BYTES])
{
    const uint32_t position = view->session.position_ms;
    const uint32_t duration = view->session.duration_ms;
    if (duration == 0) {
        snprintf(out, AKA_NP_TIME_BYTES, "LIVE");
        return;
    }
    aka_np_time(out, AKA_NP_TIME_BYTES, duration > position ? (duration - position) / MS_PER_S : 0);
}

static void progress(const aka_np_view_t *view)
{
    const uint32_t duration = view->session.duration_ms;
    if (duration == 0) {
        return;
    }
    const uint32_t position = view->session.position_ms;
    const uint64_t at = position < duration ? position : duration;
    const int width = (int)((at * 2 * AKA_LCD_WIDTH + duration) / (2 * (uint64_t)duration));
    aka_type_rect(0, 0, width, AKA_LCD_HEIGHT, AKA_INK_FLIP);
}

void aka_np_loud_now(const aka_np_view_t *view, const aka_np_frame_t *frame)
{
    static char line[LINE_BYTES]; // the UI task's own
    char text[AKA_NP_TIME_BYTES];
    aka_type_rect(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT, AKA_INK_CLEAR);
    aka_np_poster(view->title, 1, 1, 82, 38, AKA_INK_DARK, frame->moves ? frame->levels : NULL);

    int length = LIVE_WIDTH; // room for the length, the widest the time left gets
    if (view->session.duration_ms > 0) {
        aka_np_time(text, sizeof(text), view->session.duration_ms / MS_PER_S);
        length = aka_type_mini_width(text);
    }
    const int battery_x = 72 - length;
    if (!frame->low_hides) {
        aka_np_battery_lying(battery_x, BOTTOM_Y, view->battery_percent, AKA_INK_DARK);
    }
    if (view->locked) {
        aka_np_mark(AKA_NP_MARK_LOCK, battery_x - 7, 41, AKA_INK_DARK);
    }
    bottom_text(view, frame->facts, line, sizeof(line));
    aka_np_mini_in(AKA_NP_LINE_BOTTOM, line, 1, BOTTOM_Y, battery_x - (view->locked ? 10 : 3),
                   AKA_INK_DARK);
    if (!frame->times_hide) {
        time_left(view, text);
        aka_np_mini_right(text, 83, BOTTOM_Y, AKA_INK_DARK);
    }
    progress(view);
}

// "Title - Artist - Album", without what is not known.
static void facts_line(const aka_np_view_t *view, char *out, size_t size)
{
    const char *const parts[] = {view->title, view->artist, view->album};
    size_t used = 0;
    out[0] = '\0';
    for (int i = 0; i < 3 && used < size; i++) {
        if (parts[i][0] != '\0') {
            used += (size_t)snprintf(out + used, size - used, "%s%s", used > 0 ? " - " : "",
                                     parts[i]);
        }
    }
}

void aka_np_loud_card(const aka_np_view_t *view)
{
    static char line[LINE_BYTES];
    char codec[PART_BYTES];
    char bits[PART_BYTES];
    aka_np_split_badge(view->badge, codec, bits, PART_BYTES);
    aka_type_rect(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT, AKA_INK_DARK);
    aka_np_cover(view->cover, 0, 0);
    aka_np_poster(codec, 35, 1, 48, bits[0] != '\0' ? 15 : 31, AKA_INK_CLEAR, NULL);
    aka_np_poster(bits, 35, 18, 48, 14, AKA_INK_CLEAR, NULL);
    facts_line(view, line, sizeof(line));
    aka_np_mini_in(AKA_NP_LINE_BOTTOM, line, 1, 35, 82, AKA_INK_CLEAR);
    aka_np_battery_lying(1, BOTTOM_Y, view->battery_percent, AKA_INK_CLEAR);
    char number[NUMBER_BYTES] = "--%";
    if (view->battery_percent != AKA_SOC_UNKNOWN) {
        snprintf(number, sizeof(number), "%d%%", view->battery_percent);
    }
    aka_type_mini(number, 13, BOTTOM_Y, AKA_INK_CLEAR);
    char length[AKA_NP_TIME_BYTES] = "LIVE";
    if (view->session.duration_ms > 0) {
        aka_np_time(length, sizeof(length), view->session.duration_ms / MS_PER_S);
    }
    aka_np_mini_right(length, 83, BOTTOM_Y, AKA_INK_CLEAR);
}

void aka_np_loud_volume(int volume)
{
    char text[NUMBER_BYTES];
    snprintf(text, sizeof(text), "%d", volume);
    const aka_stretch_t how = {.max = 6};
    aka_type_rect(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT, AKA_INK_CLEAR);
    aka_type_stretch(text, 3, 3, 78, 42, AKA_INK_DARK, &how);
    const int height = (48 * volume + 50) / 100;
    aka_type_rect(0, AKA_LCD_HEIGHT - height, AKA_LCD_WIDTH, height, AKA_INK_FLIP);
}
