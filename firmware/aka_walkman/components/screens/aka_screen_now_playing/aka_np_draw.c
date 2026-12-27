// The layouts (docs/features.md, section 12). Runs in the UI task, whose stack
// is small: what does not fit a register stays in static memory. Plain C, tested
// on the host.
#include <stdio.h>
#include <string.h>

#include "aka_lcd.h"
#include "aka_np_priv.h"
#include "aka_ui_widgets.h"

#define ROW_6X8(n) ((n) * 8)
#define CELL_6X8 6
#define CELL_4X6 4
#define COLUMNS_6X8 14
#define BAR_INNER_6X8 11 // "[...] " fills the row
#define BAR_INNER_4X6 19
#define VOLUME_MAX 100
#define MS_PER_S 1000u

// The dense layout: the cover, the text beside it, three rows below.
#define COVER_SIDE AKA_TAGS_COVER_SIDE
#define SIDE_X 36
#define SIDE_WIDTH (AKA_LCD_WIDTH - SIDE_X)
#define SIDE_TITLE_Y 0
#define SIDE_ARTIST_Y 6
#define SIDE_ALBUM_Y 12
#define SIDE_FORMAT_Y 18
#define BATTERY_ICON_Y 24
#define BATTERY_TEXT_X (SIDE_X + 10)
#define BATTERY_TEXT_Y 25
#define BAR_Y 32
#define TIMES_Y 37
#define CONTROLS_Y 43

typedef enum { LINE_TITLE, LINE_ARTIST, LINE_ALBUM, LINE_COUNT } line_id_t;

// A scrolling line, started again when its text changes.
typedef struct {
    bool started;
    aka_marquee_t marquee;
    char text[AKA_SESSION_TEXT_MAX];
} line_t;

static line_t lines[LINE_COUNT];

void aka_np_draw_restart(void)
{
    for (int i = 0; i < LINE_COUNT; i++) {
        lines[i].started = false;
    }
}

static void scrolling(line_id_t id, int x, int y, int width, aka_lcd_font_t font,
                      const char *text)
{
    line_t *line = &lines[id];
    if (!line->started || strncmp(line->text, text, sizeof(line->text) - 1) != 0) {
        line->started = true;
        line->marquee = aka_marquee_start();
        snprintf(line->text, sizeof(line->text), "%s", text);
    }
    aka_marquee_draw(line->marquee, x, y, width, font, line->text);
}

static void right_aligned(int y, aka_lcd_font_t font, int cell, const char *text)
{
    aka_lcd_text(AKA_LCD_WIDTH - (int)strlen(text) * cell, y, font, text);
}

static void centered(int y, const char *text)
{
    aka_lcd_text((AKA_LCD_WIDTH - (int)strlen(text) * CELL_6X8) / 2, y, AKA_LCD_FONT_6X8,
                 text);
}

static const char *state_icon(const aka_np_view_t *view)
{
    return view->session.state == AKA_SESSION_PLAYING ? "||" : " >";
}

// "|<  ||  >| V42", at full volume "|<  ||  >|VMAX".
static void controls_6x8(const aka_np_view_t *view)
{
    char volume[16]; // any int
    if (view->volume >= VOLUME_MAX) {
        snprintf(volume, sizeof(volume), "VMAX");
    } else {
        snprintf(volume, sizeof(volume), " V%d", view->volume);
    }
    char row[AKA_NP_ROW_BYTES];
    snprintf(row, sizeof(row), "|<  %s  >|%s", state_icon(view), volume);
    aka_lcd_text(0, ROW_6X8(5), AKA_LCD_FONT_6X8, row);
}

static void controls_4x6(const aka_np_view_t *view)
{
    char volume[16]; // any int
    if (view->volume >= VOLUME_MAX) {
        snprintf(volume, sizeof(volume), " VMAX");
    } else {
        snprintf(volume, sizeof(volume), "  V%d", view->volume);
    }
    char row[AKA_NP_ROW_BYTES];
    snprintf(row, sizeof(row), " |<   %s   >|%s", state_icon(view), volume);
    aka_lcd_text(0, CONTROLS_Y, AKA_LCD_FONT_4X6, row);
}

// The elapsed time on the left, and on the right the length of the track, or
// with `remaining` what is left of it.
static void times(const aka_np_view_t *view, int y, aka_lcd_font_t font, int cell,
                  bool remaining)
{
    const uint32_t position = view->session.position_ms / MS_PER_S;
    const uint32_t duration = view->session.duration_ms / MS_PER_S;
    char text[AKA_NP_TIME_BYTES];
    aka_np_time(text, sizeof(text), position);
    aka_lcd_text(0, y, font, text);

    if (duration == 0) {
        snprintf(text, sizeof(text), "--:--");
    } else if (remaining) {
        text[0] = '-';
        aka_np_time(text + 1, sizeof(text) - 1, duration > position ? duration - position : 0);
    } else {
        aka_np_time(text, sizeof(text), duration);
    }
    right_aligned(y, font, cell, text);
}

// "FLAC 24/96 76%"; without the battery if the row would be too long.
static void format_row(const aka_np_view_t *view)
{
    char row[AKA_SESSION_FORMAT_MAX + 8];
    int length = 0;
    if (view->battery_percent != AKA_SOC_UNKNOWN) {
        length = snprintf(row, sizeof(row), "%s%s%d%%", view->badge,
                          view->badge[0] != '\0' ? " " : "", view->battery_percent);
    }
    const bool fits = length > 0 && length <= COLUMNS_6X8;
    aka_lcd_text(0, ROW_6X8(0), AKA_LCD_FONT_6X8, fits ? row : view->badge);
}

static void draw_text(const aka_np_view_t *view)
{
    format_row(view);
    scrolling(LINE_TITLE, 0, ROW_6X8(1), AKA_LCD_WIDTH, AKA_LCD_FONT_6X8, view->title);
    scrolling(LINE_ARTIST, 0, ROW_6X8(2), AKA_LCD_WIDTH, AKA_LCD_FONT_6X8, view->artist);

    char bar[AKA_NP_ROW_BYTES];
    aka_np_bar(bar, sizeof(bar), BAR_INNER_6X8, view->session.position_ms,
               view->session.duration_ms);
    aka_lcd_text(0, ROW_6X8(3), AKA_LCD_FONT_6X8, bar);

    times(view, ROW_6X8(4), AKA_LCD_FONT_6X8, CELL_6X8, false);
    controls_6x8(view);
}

static void cover_block(const aka_np_view_t *view)
{
    if (view->cover != NULL) {
        aka_lcd_bitmap(0, 0, COVER_SIDE, COVER_SIDE, view->cover);
        return;
    }
    aka_lcd_rect(0, 0, COVER_SIDE, COVER_SIDE, AKA_LCD_OUTLINE, true);
    const int middle = (COVER_SIDE - AKA_UI_ICON_PIXELS) / 2;
    aka_ui_icon(middle, middle, AKA_ICON_NOTE);
}

static void battery(const aka_np_view_t *view)
{
    aka_ui_icon_battery(SIDE_X, BATTERY_ICON_Y, view->battery_percent, view->charging);
    if (view->battery_percent != AKA_SOC_UNKNOWN) {
        char text[16]; // any int
        snprintf(text, sizeof(text), "%d%%", view->battery_percent);
        aka_lcd_text(BATTERY_TEXT_X, BATTERY_TEXT_Y, AKA_LCD_FONT_4X6, text);
    }
}

static void draw_dense(const aka_np_view_t *view)
{
    cover_block(view);
    scrolling(LINE_TITLE, SIDE_X, SIDE_TITLE_Y, SIDE_WIDTH, AKA_LCD_FONT_4X6, view->title);
    scrolling(LINE_ARTIST, SIDE_X, SIDE_ARTIST_Y, SIDE_WIDTH, AKA_LCD_FONT_4X6, view->artist);
    scrolling(LINE_ALBUM, SIDE_X, SIDE_ALBUM_Y, SIDE_WIDTH, AKA_LCD_FONT_4X6, view->album);
    aka_lcd_text(SIDE_X, SIDE_FORMAT_Y, AKA_LCD_FONT_4X6, view->badge);
    battery(view);

    char bar[AKA_NP_ROW_BYTES];
    aka_np_bar(bar, sizeof(bar), BAR_INNER_4X6, view->session.position_ms,
               view->session.duration_ms);
    aka_lcd_text(0, BAR_Y, AKA_LCD_FONT_4X6, bar);

    times(view, TIMES_Y, AKA_LCD_FONT_4X6, CELL_4X6, true);
    controls_4x6(view);
}

// "No track" and how long the queue is, with the controls, in both layouts.
static void draw_idle(const aka_np_view_t *view)
{
    if (view->battery_percent != AKA_SOC_UNKNOWN) {
        char text[16]; // any int
        snprintf(text, sizeof(text), "%d%%", view->battery_percent);
        right_aligned(ROW_6X8(0), AKA_LCD_FONT_6X8, CELL_6X8, text);
    }
    centered(ROW_6X8(2), "No track");
    char queue[AKA_NP_ROW_BYTES];
    snprintf(queue, sizeof(queue), "Queue: %u", (unsigned)view->queue_length);
    centered(ROW_6X8(3), queue);
    controls_6x8(view);
}

void aka_np_draw(const aka_np_view_t *view, bool dense)
{
    if (view->session.state == AKA_SESSION_STOPPED) {
        draw_idle(view);
    } else if (dense) {
        draw_dense(view);
    } else {
        draw_text(view);
    }
}
