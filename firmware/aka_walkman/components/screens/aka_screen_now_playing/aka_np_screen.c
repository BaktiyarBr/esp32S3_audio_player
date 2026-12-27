// The screen "now": its keys and its frame. Plain C, tested on the host.
//
//   knob: turn  volume          MX2  previous track
//         push  play / pause    MX1  play / pause
//         hold  other layout    MX3  next track
#include "aka_dsp.h"
#include "aka_np_priv.h"
#include "aka_ui.h"
#include "esp_log.h"

static const char *TAG = "now";

static bool dense; // the layout, in RAM only; the UI task's

static void command(aka_session_cmd_t cmd, int32_t value)
{
    const esp_err_t err = aka_session_cmd(cmd, value);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "command=%d value=%d rc=%s", (int)cmd, (int)value, esp_err_to_name(err));
    }
}

// Down as far as the knob was turned; up only a little at a time, so that no
// single event can make it loud.
static void turn_volume(int steps)
{
    const int step = steps < AKA_NP_VOLUME_STEP_UP_MAX ? steps : AKA_NP_VOLUME_STEP_UP_MAX;
    const int now = aka_dsp_volume();
    int next = now + step;
    next = next < 0 ? 0 : next > AKA_DSP_VOLUME_MAX ? AKA_DSP_VOLUME_MAX : next;
    if (next != now) {
        command(AKA_SESSION_CMD_VOLUME, next);
    }
}

static bool knob(const aka_event_key_t *key)
{
    switch (key->action) {
    case AKA_KEY_ROTATE:
        turn_volume(key->value);
        return true;
    case AKA_KEY_PUSH:
        command(AKA_SESSION_CMD_PLAY_PAUSE, 0);
        return true;
    case AKA_KEY_LONG: // held for 0.7 s
        dense = !dense;
        ESP_LOGI(TAG, "layout=%s", dense ? "dense" : "text");
        return true;
    default:
        return false;
    }
}

static bool pressed(const aka_event_key_t *key, aka_session_cmd_t cmd)
{
    if (key->action != AKA_KEY_PRESS) {
        return false;
    }
    command(cmd, 0);
    return true;
}

static bool on_event(const aka_event_key_t *key)
{
    switch (key->key) {
    case AKA_KEY_ENC:
        return knob(key);
    case AKA_KEY_MX1:
        return pressed(key, AKA_SESSION_CMD_PLAY_PAUSE);
    case AKA_KEY_MX2:
        return pressed(key, AKA_SESSION_CMD_PREV);
    case AKA_KEY_MX3:
        return pressed(key, AKA_SESSION_CMD_NEXT);
    default:
        return false; // MX4 opens the menu
    }
}

static void on_enter(void)
{
    aka_np_draw_restart();
    aka_np_port_visible(true);
}

static void on_leave(void)
{
    aka_np_port_visible(false);
}

static void draw(void)
{
    static aka_np_view_t view; // too large for the UI task's stack
    aka_np_view_gather(&view);
    aka_np_draw(&view, dense);
}

void aka_np_screen_reset(void)
{
    dense = false;
    aka_np_draw_restart();
}

static const aka_screen_ops_t NOW_OPS = {
    .on_enter = on_enter,
    .on_leave = on_leave,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(now, NOW_OPS);
_Static_assert(sizeof(AKA_NP_SCREEN) == sizeof("now"), "the name the port shows");
