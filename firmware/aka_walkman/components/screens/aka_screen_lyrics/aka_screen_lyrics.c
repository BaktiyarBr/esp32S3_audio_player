// `ui show lyrics`: of synced lyrics the current line, in the Cassette look
// between the one before and the next, in the Loud look as a poster; unsynced
// lyrics scroll down as the track goes on. It takes no keys: MX4 is the UI's
// "back". Plain C, tested on the host.
#include <stdatomic.h>
#include <string.h>

#include "aka_look.h"
#include "aka_lyrics.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"

#define PREVIOUS_Y 6
#define CURRENT_Y 21
#define NEXT_Y 39
#define RULE_UPPER_Y 15
#define RULE_LOWER_Y 33
#define TEXT_X 2
#define TEXT_WIDTH 80
#define SCROLL_PAUSE_MS 1000 // at both ends, as the kit's texts
#define SCROLL_STEP_MS 100   // per pixel
#define ROW_PIXELS 8         // of a row of unsynced lyrics
#define SLOW_MS_PER_PIXEL 250 // for a track of unknown length
#define MENU_ORDER 30

// Since when the lines on the screen scroll; the UI task's.
static struct {
    bool running;
    uint32_t serial;
    int line;
    uint32_t start_ms;
} scrolling;

static atomic_bool entered; // nothing of this visit has been compared yet

// What a frame shows, to know when to draw the next one; the lyrics task's.
typedef struct {
    uint32_t serial;
    size_t count;
    int line;
    int offset;
} frame_t;

// How far unsynced lyrics have moved up: all of them pass in one track.
static int scroll_offset(const aka_lyrics_view_t *view)
{
    const int height = (int)view->lyrics->row_count * ROW_PIXELS;
    if (view->lyrics->synced || height <= AKA_LCD_HEIGHT) {
        return 0;
    }
    const int travel = height - AKA_LCD_HEIGHT;
    const uint64_t offset = view->duration_ms > 0
                                ? (uint64_t)travel * view->position_ms / view->duration_ms
                                : view->position_ms / SLOW_MS_PER_PIXEL;
    return offset < (uint64_t)travel ? (int)offset : travel;
}

// How far a text `distance` pixels too wide has moved: it waits, moves to its
// end, waits and starts over.
static int moved(int distance)
{
    const uint32_t end = SCROLL_PAUSE_MS + (uint32_t)distance * SCROLL_STEP_MS;
    const uint32_t at = (aka_ui_now_ms() - scrolling.start_ms) % (end + SCROLL_PAUSE_MS);
    if (at >= end) {
        aka_ui_redraw_in(end + SCROLL_PAUSE_MS - at);
        return distance;
    }
    const uint32_t scrolled = at > SCROLL_PAUSE_MS ? at - SCROLL_PAUSE_MS : 0;
    aka_ui_redraw_in(at < SCROLL_PAUSE_MS ? SCROLL_PAUSE_MS + SCROLL_STEP_MS - at
                                          : SCROLL_STEP_MS - scrolled % SCROLL_STEP_MS);
    return (int)(scrolled / SCROLL_STEP_MS);
}

// Line `index`, if there is one, in the middle at `y`, or scrolling if it is too
// wide.
static void line_at(const aka_lyrics_t *lyrics, int index, int y, bool bold)
{
    if (index < 0 || (size_t)index >= lyrics->count) {
        return;
    }
    const char *text = lyrics->lines[index].text;
    const int width = bold ? aka_type_bold_width(text) : aka_type_mini_width(text);
    const int x = width > TEXT_WIDTH ? TEXT_X - moved(width - TEXT_WIDTH)
                                     : TEXT_X + (TEXT_WIDTH - width + 1) / 2;
    const aka_area_t before = aka_type_clip((aka_area_t){TEXT_X, y - 3, TEXT_WIDTH, 12});
    if (bold) {
        aka_type_bold(text, x, y, AKA_INK_DARK);
    } else {
        aka_type_mini(text, x, y, AKA_INK_DARK);
    }
    (void)aka_type_clip(before);
}

static void draw_synced(const aka_lyrics_view_t *view)
{
    if (!scrolling.running || scrolling.serial != view->serial || scrolling.line != view->line) {
        scrolling.running = true;
        scrolling.serial = view->serial;
        scrolling.line = view->line;
        scrolling.start_ms = aka_ui_now_ms();
    }
    if (aka_look() == AKA_LOOK_LOUD) {
        if (view->line < 0) {
            line_at(view->lyrics, 0, NEXT_Y, false); // what comes
        } else {
            aka_look_poster(1, 1, 82, 46, view->lyrics->lines[view->line].text);
        }
        return;
    }
    aka_type_rect(0, RULE_UPPER_Y, AKA_LCD_WIDTH, 1, AKA_INK_DARK);
    aka_type_rect(0, RULE_LOWER_Y, AKA_LCD_WIDTH, 1, AKA_INK_DARK);
    line_at(view->lyrics, view->line - 1, PREVIOUS_Y, false);
    line_at(view->lyrics, view->line, CURRENT_Y, true);
    line_at(view->lyrics, view->line + 1, NEXT_Y, false);
}

static void draw_unsynced(const aka_lyrics_view_t *view)
{
    static char text[AKA_LYRICS_COLUMNS * 4 + 1];
    const int offset = scroll_offset(view);
    for (size_t row = (size_t)(offset / ROW_PIXELS); row < view->lyrics->row_count; row++) {
        const int y = (int)row * ROW_PIXELS - offset;
        if (y >= AKA_LCD_HEIGHT) {
            break;
        }
        const aka_lyrics_row_t *from = &view->lyrics->rows[row];
        const size_t bytes = from->bytes < sizeof(text) ? from->bytes : sizeof(text) - 1;
        memcpy(text, from->text, bytes);
        text[bytes] = '\0';
        aka_type_mini(text, TEXT_X, y + 1, AKA_INK_DARK);
    }
}

static void draw(void)
{
    aka_lyrics_view_t view;
    aka_lyrics_lock(&view);
    if (view.loading) {
        // Blank for the moment it takes.
    } else if (view.lyrics->count == 0) {
        aka_look_notice(AKA_LOOK_ICON_LYRICS, "Lyrics", "No lyrics");
    } else if (view.lyrics->synced) {
        draw_synced(&view);
    } else {
        draw_unsynced(&view);
    }
    aka_lyrics_unlock();
}

// In the lyrics task: draws again when the lyrics or the place in them change.
static void watch(void)
{
    static frame_t seen;
    aka_lyrics_view_t view;
    aka_lyrics_lock(&view);
    const frame_t frame = {.serial = view.serial,
                           .count = view.lyrics->count,
                           .line = view.line,
                           .offset = view.lyrics->count > 0 ? scroll_offset(&view) : 0};
    aka_lyrics_unlock();
    // What was seen on an earlier visit says nothing about what is drawn now.
    if (atomic_exchange(&entered, false) || frame.serial != seen.serial || frame.count != seen.count
        || frame.line != seen.line || frame.offset != seen.offset) {
        seen = frame;
        aka_ui_redraw();
    }
}

static void on_enter(void)
{
    scrolling.running = false;
    atomic_store(&entered, true);
    aka_lyrics_watch(watch);
}

static void on_leave(void)
{
    aka_lyrics_watch(NULL);
}

static const aka_screen_ops_t LYRICS_OPS = {
    .on_enter = on_enter,
    .on_leave = on_leave,
    .draw = draw,
};

AKA_SCREEN(lyrics, LYRICS_OPS);
AKA_MENU_ITEM("Lyrics", lyrics, MENU_ORDER);
