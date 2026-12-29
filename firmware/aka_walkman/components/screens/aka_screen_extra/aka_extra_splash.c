// The boot splash, as `splash` in design/lcd/looks.js: a tape that winds or a
// word that stands up, and the firmware version, for at least a second, drawn by
// the UI task while the other modules start. Plain C, tested on the host.
//
// Screens that start later may replace or cover the first screen. The splash
// then puts itself back on top, and uncovers them when its time is over. A
// `ui` command typed at the console ends it at once.
#include <stdio.h>
#include <string.h>

#include "aka_extra_priv.h"
#include "aka_look.h"
#include "aka_tape.h"
#include "esp_log.h"

#define VERSION_BYTES 40
#define TAPE_MS 3000 // the tape runs from one reel to the other
#define WORD_MS 4000 // Loud type's word stands up again
#define GROW_MS 1200 // and takes this long
#define VERSION_Y 41
#define VERSION_BOX_X 2
#define VERSION_BOX 80
#define LOUD_VERSION_RIGHT 82
#define LOUD_VERSION_BOX 50

static const char *TAG = "ui";

// Used by the UI task, after aka_extra_splash_start(); the console may ask the
// splash to leave.
static struct {
    bool drawn;
    bool done;     // leaving on purpose
    bool covering; // another screen lies underneath
    bool popped;   // tried to uncover it
    bool asked;    // to go, since it last became visible
    uint32_t since_ms;
    uint32_t left_ms; // when it last asked to go
} splash;

// "v1.4.0" from "1.4.0"; a version that does not start with a digit as it is.
static void version_text(char out[VERSION_BYTES])
{
    const char *version = aka_extra_port_version();
    const bool number = version[0] >= '0' && version[0] <= '9';
    snprintf(out, VERSION_BYTES, "%s%s", number ? "v" : "", version);
}

// In a box `box` wide from `x`: centred, or cut at the right if it is too long.
static void version_in(int x, int box, aka_ink_t ink)
{
    char version[VERSION_BYTES];
    version_text(version);
    const int width = aka_type_mini_width(version);
    const aka_area_t before = aka_type_clip((aka_area_t){x, VERSION_Y, box, AKA_TYPE_MINI_HEIGHT});
    aka_type_mini(version, width < box ? x + (box - width + 1) / 2 : x, VERSION_Y, ink);
    (void)aka_type_clip(before);
}

// A cassette being wound, `ms` after the start.
static void draw_cassette(uint32_t ms)
{
    aka_tape_draw((int)(ms % TAPE_MS * AKA_TAPE_WHOLE / TAPE_MS), ms);
    aka_type_bold("aka walkman", AKA_TAPE_LABEL_X, AKA_TAPE_TITLE_Y, AKA_INK_DARK);
    aka_type_mini("Starting", AKA_TAPE_LABEL_X, AKA_TAPE_HINT_Y, AKA_INK_DARK);
    version_in(VERSION_BOX_X, VERSION_BOX, AKA_INK_CLEAR);
}

// One letter after the other stands up; `ctx` points at how far that is, 0..1.
static float grow_of(int index, int count, void *ctx)
{
    (void)count;
    const float grow = *(const float *)ctx * 2.0f - (float)index * 0.4f;
    return grow < 0.2f ? 0.2f : (grow > 1.0f ? 1.0f : grow);
}

static void draw_loud(uint32_t ms, bool moves)
{
    const uint32_t at = ms % WORD_MS;
    float grown = !moves || at >= GROW_MS ? 1.0f : (float)at / (float)GROW_MS;
    const aka_stretch_t how = {.max = 6, .grow = grow_of, .ctx = &grown};
    aka_type_rect(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT, AKA_INK_CLEAR);
    aka_type_stretch("aka", 2, 2, 80, 36, AKA_INK_DARK, &how);
    aka_type_mini("Walkman", 2, VERSION_Y, AKA_INK_DARK);
    char version[VERSION_BYTES];
    version_text(version);
    const int width = aka_type_mini_width(version);
    const int box = width < LOUD_VERSION_BOX ? width : LOUD_VERSION_BOX;
    version_in(LOUD_VERSION_RIGHT - box, box, AKA_INK_DARK);
}

// The picture `ms` after the first one; still if nothing may move.
static void draw_picture(uint32_t ms)
{
    const bool moves = aka_ui_may_move();
    if (moves) {
        aka_ui_redraw_in(AKA_EXTRA_FRAME_MS);
    }
    aka_type_no_clip();
    if (aka_look() == AKA_LOOK_LOUD) {
        draw_loud(ms, moves);
    } else {
        draw_cassette(moves ? ms : 0);
    }
}

// Gives the display to whatever comes after the splash.
static void leave_splash(uint32_t now)
{
    // The UI may draw again before it has taken the last request.
    if (splash.asked && now - splash.left_ms < AKA_EXTRA_ANIMATION_MS) {
        return;
    }
    splash.done = true;
    splash.asked = true;
    splash.left_ms = now;
    if (splash.covering && !splash.popped) {
        splash.popped = true;
        (void)aka_ui_pop(); // does nothing if the splash is the only screen
        return;
    }
    (void)aka_ui_replace("home");
}

static void on_enter(void)
{
    splash.popped = false;
    splash.asked = false;
    aka_extra_shown(AKA_EXTRA_SPLASH, true);
}

static void on_leave(void)
{
    aka_extra_shown(AKA_EXTRA_SPLASH, false);
    if (!splash.done) {
        splash.covering = true;
        (void)aka_ui_push("splash"); // a lost one is logged by the UI
    }
}

// Keys do nothing while it is up.
static bool on_event(const aka_event_key_t *key)
{
    (void)key;
    return true;
}

static void draw(void)
{
    const uint32_t now = aka_extra_port_now_ms();
    draw_picture(splash.drawn ? now - splash.since_ms : 0);
    if (!splash.drawn) {
        splash.drawn = true;
        splash.since_ms = now;
        ESP_LOGI(TAG, "splash shown");
    } else if (now - splash.since_ms >= AKA_EXTRA_SPLASH_MS) {
        leave_splash(now);
    }
}

static const aka_screen_ops_t SPLASH_OPS = {
    .on_enter = on_enter,
    .on_leave = on_leave,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(splash, SPLASH_OPS);

void aka_extra_splash_start(void)
{
    memset(&splash, 0, sizeof(splash));
    (void)aka_ui_replace("splash");
}

void aka_extra_splash_end(void)
{
    if (aka_extra_visible(AKA_EXTRA_SPLASH)) {
        leave_splash(aka_extra_port_now_ms());
    }
}
