// The boot splash: the logo and the firmware version for at least a second,
// drawn by the UI task while the other modules start. Plain C, tested on the
// host.
//
// Screens that start later may replace or cover the first screen. The splash
// then puts itself back on top, and uncovers them when its time is over. A
// `ui` command typed at the console ends it at once.
#include <stdio.h>
#include <string.h>

#include "aka_extra_priv.h"
#include "esp_log.h"

#define LOGO_WIDTH 64
#define LOGO_HEIGHT 32
#define LOGO_ROW_BYTES (LOGO_WIDTH / 8)
#define LOGO_X ((AKA_LCD_WIDTH - LOGO_WIDTH) / 2)
#define LOGO_Y 2
#define VERSION_Y 38
#define VERSION_BYTES 40

// The logo is the text "aka" in the 5 x 7 shapes of the large font, each pixel
// SCALE_X wide and SCALE_Y high.
#define GLYPH_WIDTH 5
#define GLYPH_HEIGHT 7
#define GLYPH_PITCH 6
#define SCALE_X 3
#define SCALE_Y 4
#define TEXT_GLYPHS 3
#define TEXT_WIDTH ((TEXT_GLYPHS * GLYPH_PITCH - 1) * SCALE_X)
#define TEXT_LEFT ((LOGO_WIDTH - TEXT_WIDTH) / 2)
#define TEXT_TOP ((LOGO_HEIGHT - GLYPH_HEIGHT * SCALE_Y) / 2)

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

// Rows of a glyph, the leftmost pixel in bit 4.
static const uint8_t GLYPH_A[GLYPH_HEIGHT] = {0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F};
static const uint8_t GLYPH_K[GLYPH_HEIGHT] = {0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12};

// Sets one pixel of the text, scaled up, in the logo.
static void set_block(uint8_t *bits, int left, int top)
{
    for (int y = top; y < top + SCALE_Y; y++) {
        for (int x = left; x < left + SCALE_X; x++) {
            bits[y * LOGO_ROW_BYTES + x / 8] |= (uint8_t)(0x80u >> (x % 8));
        }
    }
}

static void build_logo(uint8_t bits[LOGO_HEIGHT * LOGO_ROW_BYTES])
{
    static const uint8_t *const TEXT[TEXT_GLYPHS] = {GLYPH_A, GLYPH_K, GLYPH_A};
    memset(bits, 0, LOGO_HEIGHT * LOGO_ROW_BYTES);
    for (int i = 0; i < TEXT_GLYPHS; i++) {
        for (int row = 0; row < GLYPH_HEIGHT; row++) {
            for (int column = 0; column < GLYPH_WIDTH; column++) {
                if (TEXT[i][row] & (1u << (GLYPH_WIDTH - 1 - column))) {
                    set_block(bits, TEXT_LEFT + (i * GLYPH_PITCH + column) * SCALE_X,
                              TEXT_TOP + row * SCALE_Y);
                }
            }
        }
    }
}

static void draw_picture(void)
{
    uint8_t logo[LOGO_HEIGHT * LOGO_ROW_BYTES];
    build_logo(logo);
    aka_lcd_bitmap(LOGO_X, LOGO_Y, LOGO_WIDTH, LOGO_HEIGHT, logo);

    char version[VERSION_BYTES];
    snprintf(version, sizeof(version), "fw %s", aka_extra_port_version());
    const bool fits = strlen(version) * 6 <= AKA_LCD_WIDTH;
    aka_extra_center(VERSION_Y, fits ? AKA_LCD_FONT_6X8 : AKA_LCD_FONT_4X6, version);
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
    draw_picture();
    const uint32_t now = aka_extra_port_now_ms();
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
