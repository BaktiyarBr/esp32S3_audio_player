// The critical battery warning and the charging screen. Plain C, tested on the
// host.
#include <stdio.h>

#include "aka_extra_priv.h"
#include "aka_look.h"

#define TEXT_BYTES 32

// Used by the UI task only: the MX4 press on the charging screen was a long one.
static bool lock_gesture;
static uint32_t charging_since_ms;

static bool is_percent(int percent)
{
    return percent >= 0 && percent <= 100;
}

static void draw_warning(void)
{
    if (aka_extra_warning_over()) {
        aka_extra_close(AKA_EXTRA_WARNING);
    }
    char text[TEXT_BYTES] = "Plug in now";
    const int percent = aka_extra_port_battery_percent();
    if (is_percent(percent)) {
        snprintf(text, sizeof(text), "%d%% Plug in now", percent);
    }
    aka_look_notice(AKA_LOOK_ICON_BATTERY, "Battery", text);
}

// The charge as something that runs, with the time it still takes.
static void draw_charging(void)
{
    if (!aka_extra_charging_idle()) {
        aka_extra_close(AKA_EXTRA_CHARGING);
    }
    const int percent = aka_extra_port_battery_percent();
    if (!is_percent(percent)) {
        aka_look_notice(AKA_LOOK_ICON_BATTERY, "Charging", "Plugged in");
        return;
    }
    char hint[TEXT_BYTES] = "Plugged in";
    const int minutes = aka_extra_port_minutes_to_full();
    if (minutes >= 0) {
        snprintf(hint, sizeof(hint), "Full in %d:%02d", minutes / 60, minutes % 60);
    }
    aka_extra_progress_draw("Charging", hint, percent, charging_since_ms);
}

// Any key closes it; the lock gesture (MX4 held) does not.
static bool charging_event(const aka_event_key_t *key)
{
    if (key->action == AKA_KEY_PRESS) {
        lock_gesture = false;
    } else if (key->action == AKA_KEY_LONG && key->key == AKA_KEY_MX4) {
        lock_gesture = true;
    }
    const bool done = key->action == AKA_KEY_PUSH || key->action == AKA_KEY_ROTATE
                      || (key->action == AKA_KEY_RELEASE && !lock_gesture);
    if (done) {
        aka_extra_close(AKA_EXTRA_CHARGING);
    }
    return true;
}

static void charging_enter(void)
{
    lock_gesture = false;
    charging_since_ms = aka_extra_port_now_ms();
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
