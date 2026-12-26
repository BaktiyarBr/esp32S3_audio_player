// The critical battery warning and the charging animation. Plain C, tested on
// the host.
#include <stdio.h>

#include "aka_extra_priv.h"

#define FRAME_Y 9
#define WARNING_Y 13
#define ADVICE_Y 35

#define BODY_X 12
#define BODY_Y 14
#define BODY_WIDTH 56
#define BODY_HEIGHT 19
#define TIP_WIDTH 3
#define TIP_HEIGHT 9
#define SEGMENTS 4
#define SEGMENT_WIDTH 12
#define SEGMENT_PITCH 13
#define SEGMENT_HEIGHT (BODY_HEIGHT - 4)
#define FILL_STEP_MS 400
#define STATUS_Y 38

// Used by the UI task only: the MX4 press on the charging screen was a long one.
static bool lock_gesture;

static void draw_warning(void)
{
    if (aka_extra_warning_over()) {
        aka_extra_close(AKA_EXTRA_WARNING);
    }
    aka_ui_status_bar();
    aka_lcd_rect(0, FRAME_Y, AKA_LCD_WIDTH, AKA_LCD_HEIGHT - FRAME_Y, AKA_LCD_OUTLINE, true);
    aka_extra_center(WARNING_Y, AKA_LCD_FONT_6X8, "BATTERY");
    aka_extra_center(WARNING_Y + AKA_UI_ROW_PIXELS + 1, AKA_LCD_FONT_6X8, "CRITICAL");
    aka_extra_center(ADVICE_Y, AKA_LCD_FONT_6X8, "CHARGE NOW");
}

// A battery that fills one segment after the other, again and again.
static void draw_filling_battery(uint32_t now_ms)
{
    aka_lcd_rect(BODY_X, BODY_Y, BODY_WIDTH, BODY_HEIGHT, AKA_LCD_OUTLINE, true);
    aka_lcd_rect(BODY_X + BODY_WIDTH, BODY_Y + (BODY_HEIGHT - TIP_HEIGHT) / 2, TIP_WIDTH,
                 TIP_HEIGHT, AKA_LCD_FILLED, true);
    const int filled = (int)(now_ms / FILL_STEP_MS % (SEGMENTS + 1));
    for (int i = 0; i < filled; i++) {
        aka_lcd_rect(BODY_X + 2 + i * SEGMENT_PITCH, BODY_Y + 2, SEGMENT_WIDTH, SEGMENT_HEIGHT,
                     AKA_LCD_FILLED, true);
    }
}

static void draw_charging(void)
{
    if (!aka_extra_charging_idle()) {
        aka_extra_close(AKA_EXTRA_CHARGING);
    }
    aka_ui_status_bar();
    draw_filling_battery(aka_extra_port_now_ms());
    char text[24] = "CHARGING";
    const int percent = aka_extra_port_battery_percent();
    if (percent >= 0 && percent <= 100) {
        snprintf(text, sizeof(text), "CHARGING %d%%", percent);
    }
    aka_extra_center(STATUS_Y, AKA_LCD_FONT_6X8, text);
}

// Any key closes it; the lock gesture (MX4 held) does not.
static bool charging_event(const aka_event_key_t *key)
{
    if (key->action == AKA_KEY_PRESS) {
        lock_gesture = false;
    } else if (key->action == AKA_KEY_LONG && key->key == AKA_KEY_MX4) {
        lock_gesture = true;
    }
    const bool done = key->action == AKA_KEY_PUSH || key->action == AKA_KEY_ROTATE ||
                      (key->action == AKA_KEY_RELEASE && !lock_gesture);
    if (done) {
        aka_extra_close(AKA_EXTRA_CHARGING);
    }
    return true;
}

static void charging_enter(void)
{
    lock_gesture = false;
    aka_extra_shown(AKA_EXTRA_CHARGING, true);
}

static void charging_leave(void)
{
    aka_extra_shown(AKA_EXTRA_CHARGING, false);
}

static void warning_enter(void)
{
    aka_extra_shown(AKA_EXTRA_WARNING, true);
}

static void warning_leave(void)
{
    aka_extra_shown(AKA_EXTRA_WARNING, false);
}

static bool warning_event(const aka_event_key_t *key)
{
    return aka_extra_close_on_select(key, AKA_EXTRA_WARNING);
}

static const aka_screen_ops_t WARNING_OPS = {
    .on_enter = warning_enter,
    .on_leave = warning_leave,
    .on_event = warning_event,
    .draw = draw_warning,
};

static const aka_screen_ops_t CHARGING_OPS = {
    .on_enter = charging_enter,
    .on_leave = charging_leave,
    .on_event = charging_event,
    .draw = draw_charging,
};

AKA_SCREEN(battery, WARNING_OPS);
AKA_SCREEN(charging, CHARGING_OPS);
