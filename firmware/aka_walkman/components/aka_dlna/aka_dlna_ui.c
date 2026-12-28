// Main menu "DLNA": the screen that turns the renderer on and off and shows the
// name to look for. Pushing the knob switches between its mode and local.
#include <string.h>

#include "aka_dlna_priv.h"
#include "aka_events.h"
#include "aka_lcd.h"
#include "aka_mode.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"

#define TAG "dlna"
#define HEADER_Y 8
#define STATE_Y 16
#define NAME_Y 24
#define HINT_Y 40
#define MENU_ORDER 61

static aka_marquee_t marquee; // the UI task's

static bool with_airplay(void)
{
    return strcmp(aka_mode_current(), "airplay") == 0;
}

static bool on(void)
{
    return with_airplay() || strcmp(aka_mode_current(), AKA_DLNA_MODE) == 0;
}

static void enter(void)
{
    marquee = aka_marquee_start();
}

static void draw(void)
{
    aka_ui_status_bar();
    aka_ui_header(HEADER_Y, "DLNA", on() ? "ON" : "OFF");
    aka_lcd_text(0, STATE_Y, AKA_LCD_FONT_6X8, on() ? "Play to:" : "Renderer off");
    if (on()) {
        aka_marquee_draw(marquee, 0, NAME_Y, AKA_LCD_WIDTH, AKA_LCD_FONT_6X8, aka_dlna_name());
    }
    aka_lcd_text(0, HINT_Y, AKA_LCD_FONT_6X8, with_airplay() ? "With AirPlay"
                                               : on()         ? "Push: off"
                                                              : "Push: on");
}

static bool event(const aka_event_key_t *key)
{
    // Beside AirPlay the renderer goes off with it, not from here.
    if (key->key != AKA_KEY_ENC || key->action != AKA_KEY_PUSH || with_airplay()) {
        return false;
    }
    const esp_err_t err = aka_mode_request(on() ? AKA_MODE_LOCAL : AKA_DLNA_MODE);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mode rc=%s", esp_err_to_name(err));
    }
    aka_ui_redraw();
    return true;
}

static const aka_screen_ops_t OPS = {.on_enter = enter, .draw = draw, .on_event = event};

AKA_SCREEN(dlna, OPS);
AKA_MENU_ITEM("DLNA", dlna, MENU_ORDER);
