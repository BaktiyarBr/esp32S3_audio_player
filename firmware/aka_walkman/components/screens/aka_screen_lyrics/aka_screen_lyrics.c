// `ui show lyrics`: of synced lyrics the line before, the current one (large,
// scrolling sideways if it is too wide) and the next; unsynced lyrics scroll
// down as the track goes on. Plain C, tested on the host.
#include <stdatomic.h>
#include <string.h>

#include "aka_lcd.h"
#include "aka_lyrics.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"

#define PREVIOUS_Y 8
#define CURRENT_Y 20
#define NEXT_Y 34
#define NONE_Y 20
#define CELL_6X8 6
#define SLOW_MS_PER_PIXEL 250 // for a track of unknown length
#define MENU_ORDER 30
// An MX4 press that nothing follows goes back after this: more than the 0.7 s
// of a long press, which must not. A key gives a release, which the UI takes
// as "back" itself; `ui key mx4 press` gives only the press.
#define LONE_PRESS_MS 800

// The marquee of the current line; the UI task's.
static struct {
    bool running;
    uint32_t serial;
    int line;
    aka_marquee_t marquee;
} scrolling;

static atomic_uint pressed_at; // of MX4, 0: not waiting
static atomic_bool entered;    // nothing of this visit has been compared yet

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
    const int height = (int)view->lyrics->row_count * AKA_UI_ROW_PIXELS;
    if (view->lyrics->synced || height <= AKA_LCD_HEIGHT) {
        return 0;
    }
    const int travel = height - AKA_LCD_HEIGHT;
    const uint64_t offset = view->duration_ms > 0
                                ? (uint64_t)travel * view->position_ms / view->duration_ms
                                : view->position_ms / SLOW_MS_PER_PIXEL;
    return offset < (uint64_t)travel ? (int)offset : travel;
}

static void small_line(int y, const aka_lyrics_t *lyrics, int index)
{
    if (index >= 0 && (size_t)index < lyrics->count) {
        aka_lcd_text(0, y, AKA_LCD_FONT_4X6, lyrics->lines[index].text);
    }
}

static void current_line(const aka_lyrics_view_t *view)
{
    if (view->line < 0) {
        return;
    }
    if (!scrolling.running || scrolling.serial != view->serial
        || scrolling.line != view->line) {
        scrolling.running = true;
        scrolling.serial = view->serial;
        scrolling.line = view->line;
        scrolling.marquee = aka_marquee_start();
    }
    aka_marquee_draw(scrolling.marquee, 0, CURRENT_Y, AKA_LCD_WIDTH, AKA_LCD_FONT_6X8,
                     view->lyrics->lines[view->line].text);
}

static void draw_synced(const aka_lyrics_view_t *view)
{
    small_line(PREVIOUS_Y, view->lyrics, view->line - 1);
    current_line(view);
    small_line(NEXT_Y, view->lyrics, view->line + 1);
}

static void draw_unsynced(const aka_lyrics_view_t *view)
{
    static char text[AKA_LYRICS_COLUMNS * 4 + 1];
    const int offset = scroll_offset(view);
    for (size_t row = (size_t)(offset / AKA_UI_ROW_PIXELS); row < view->lyrics->row_count;
         row++) {
        const int y = (int)row * AKA_UI_ROW_PIXELS - offset;
        if (y >= AKA_LCD_HEIGHT) {
            break;
        }
        const aka_lyrics_row_t *from = &view->lyrics->rows[row];
        const size_t bytes = from->bytes < sizeof(text) ? from->bytes : sizeof(text) - 1;
        memcpy(text, from->text, bytes);
        text[bytes] = '\0';
        aka_lcd_text(0, y, AKA_LCD_FONT_6X8, text);
    }
}

static void draw(void)
{
    static const char none[] = "No lyrics";
    aka_lyrics_view_t view;
    aka_lyrics_lock(&view);
    if (view.loading) {
        // Blank for the moment it takes.
    } else if (view.lyrics->count == 0) {
        aka_lcd_text((AKA_LCD_WIDTH - (int)strlen(none) * CELL_6X8) / 2, NONE_Y,
                     AKA_LCD_FONT_6X8, none);
    } else if (view.lyrics->synced) {
        draw_synced(&view);
    } else {
        draw_unsynced(&view);
    }
    aka_lyrics_unlock();
}

static void go_back_after_a_lone_press(uint32_t now_ms)
{
    unsigned at = atomic_load(&pressed_at);
    if (at != 0 && (int32_t)(now_ms - at) >= LONE_PRESS_MS
        && atomic_compare_exchange_strong(&pressed_at, &at, 0)) {
        (void)aka_ui_pop(); // a lost message is logged by the UI
    }
}

// In the lyrics task: draws again when the lyrics or the place in them change.
static void watch(uint32_t now_ms)
{
    static frame_t seen;
    go_back_after_a_lone_press(now_ms);
    aka_lyrics_view_t view;
    aka_lyrics_lock(&view);
    const frame_t frame = {.serial = view.serial,
                           .count = view.lyrics->count,
                           .line = view.line,
                           .offset = view.lyrics->count > 0 ? scroll_offset(&view) : 0};
    aka_lyrics_unlock();
    // What was seen on an earlier visit says nothing about what is drawn now.
    if (atomic_exchange(&entered, false) || frame.serial != seen.serial
        || frame.count != seen.count || frame.line != seen.line || frame.offset != seen.offset) {
        seen = frame;
        aka_ui_redraw();
    }
}

static bool on_event(const aka_event_key_t *key)
{
    if (key->key == AKA_KEY_MX4) {
        const bool pressed = key->action == AKA_KEY_PRESS;
        atomic_store(&pressed_at, pressed ? aka_lyrics_now_ms() | 1u : 0u);
    }
    return false; // MX4 goes back
}

static void on_enter(void)
{
    atomic_store(&pressed_at, 0);
    scrolling.running = false;
    atomic_store(&entered, true);
    aka_lyrics_watch(watch);
}

static void on_leave(void)
{
    aka_lyrics_watch(NULL);
    atomic_store(&pressed_at, 0);
}

static const aka_screen_ops_t LYRICS_OPS = {
    .on_enter = on_enter,
    .on_leave = on_leave,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(lyrics, LYRICS_OPS);
AKA_MENU_ITEM("Lyrics", lyrics, MENU_ORDER);
