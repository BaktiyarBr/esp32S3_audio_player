// The hidden animation, in a loop until a key is used. The About screen opens it
// (aka_konami.h). animation.1bpp holds full-screen frames for aka_lcd_bitmap();
// tools/convert_gif.py makes your own in local/ from any GIF. Plain C, tested on
// the host.
#include <stddef.h>

#include "aka_ui.h"
#include "aka_ui_widgets.h"

#define ABOUT_SCREEN "settings_about" // where the key sequence is entered
#define FRAME_MS 100
#define FRAME_BYTES ((AKA_LCD_WIDTH + 7) / 8 * AKA_LCD_HEIGHT)

extern const uint8_t frames_start[] asm("_binary_animation_1bpp_start");
extern const uint8_t frames_end[] asm("_binary_animation_1bpp_end");

static uint32_t start_ms; // UI task only

static void on_enter(void)
{
    start_ms = aka_ui_now_ms();
}

// Shows About instead of going one screen back: two keys can be waiting before
// the first has had its effect. Holding play/pause then opens the source picker
// on top of About.
static void leave(void)
{
    if (aka_ui_show(ABOUT_SCREEN) == ESP_ERR_NOT_FOUND) {
        (void)aka_ui_pop(); // a build without the settings screens
    }
}

static bool on_event(const aka_event_key_t *key)
{
    if (key->key == AKA_KEY_MX4) {
        return false; // goes back by itself, on its release
    }
    if (key->action == AKA_KEY_PRESS || key->action == AKA_KEY_PUSH
        || key->action == AKA_KEY_ROTATE) {
        leave(); // a lost message is logged by the UI
    }
    return true;
}

static void draw(void)
{
    const size_t count = (size_t)(frames_end - frames_start) / FRAME_BYTES;
    if (count == 0) {
        return;
    }
    const uint32_t elapsed = aka_ui_now_ms() - start_ms;
    const size_t frame = elapsed / FRAME_MS % count;
    aka_lcd_bitmap(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT, frames_start + frame * FRAME_BYTES);
    aka_ui_redraw_in(FRAME_MS - elapsed % FRAME_MS);
}

static const aka_screen_ops_t OPS = {
    .on_enter = on_enter,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(animation, OPS);
