// The screen "now": its keys, its clocks and its frame. Reels and letters move
// only while a track plays and pictures may move; otherwise it is drawn when
// what it shows changes, once a second while playing, and the sound is not
// analysed. Plain C, tested on the host.
//
//   knob: turn  volume          MX2  previous track
//         push  play / pause    MX1  play / pause, on its release
//         hold  track card      MX3  next track
//
// Holding MX1 opens the source picker (aka_screen_extra), so it must not play or
// pause on its press.
#include <string.h>

#include "aka_dsp.h"
#include "aka_look.h"
#include "aka_np_priv.h"
#include "aka_power.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"

#define SECOND_MS 1000u
#define BLINK_MS 1200u // the times of a paused track
#define BLINK_SHOWN_MS 800u
#define LOW_BLINK_MS 1000u // a low battery, while the screen moves
#define LOW_SHOWN_MS 600u
#define FACTS_TURN_MS 9000u // Loud type's bottom line
#define FACTS_FROM_MS 6000u
// A longer gap between two pictures is no time that the reels have turned.
#define REEL_GAP_MS 500u
// A second and the port's period, so that it never fires while the port draws.
#define POSITION_WAIT_MS 1250u

static const char *TAG = "now";

// The UI task's.
static struct {
    bool card; // open; in RAM only
    bool volume;
    bool play_due; // MX1 went down here and has not been held
    uint32_t volume_until_ms;
    uint32_t track; // hash of what plays, 0: nothing yet
    uint32_t track_ms; // since when
    aka_session_state_t state; // of the last picture
    uint32_t paused_ms;        // since when
    bool turned;               // the last picture moved
    uint32_t drawn_ms;
    uint32_t reel_ms;
} screen;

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
    screen.volume = true;
    screen.volume_until_ms = aka_ui_now_ms() + AKA_NP_VOLUME_MS;
}

static void toggle_card(void)
{
    // With nothing to play there is no track to have a card of.
    if (screen.state == AKA_SESSION_STOPPED) {
        return;
    }
    screen.card = !screen.card;
    screen.volume = false;
    ESP_LOGI(TAG, "card=%s", screen.card ? "open" : "closed");
}

static bool knob(const aka_event_key_t *key)
{
    switch (key->action) {
    case AKA_KEY_ROTATE: turn_volume(key->value); return true;
    case AKA_KEY_PUSH: command(AKA_SESSION_CMD_PLAY_PAUSE, 0); return true;
    case AKA_KEY_LONG: toggle_card(); return true; // held for 0.7 s
    default: return false;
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

// Play / pause on the release of a press that this screen got and that did not
// turn into a long one.
static bool play_key(const aka_event_key_t *key)
{
    switch (key->action) {
    case AKA_KEY_PRESS: screen.play_due = true; return true;
    case AKA_KEY_LONG: screen.play_due = false; return true;
    case AKA_KEY_RELEASE:
        if (screen.play_due) {
            screen.play_due = false;
            command(AKA_SESSION_CMD_PLAY_PAUSE, 0);
        }
        return true;
    default: return false;
    }
}

static bool on_event(const aka_event_key_t *key)
{
    switch (key->key) {
    case AKA_KEY_ENC: return knob(key);
    case AKA_KEY_MX1: return play_key(key);
    case AKA_KEY_MX2: return pressed(key, AKA_SESSION_CMD_PREV);
    case AKA_KEY_MX3: return pressed(key, AKA_SESSION_CMD_NEXT);
    default: return false; // MX4 opens the menu
    }
}

// What a new visit starts over with.
static void restart(void)
{
    screen.volume = false;
    screen.play_due = false;
    screen.track = 0;
    screen.state = AKA_SESSION_STOPPED;
    screen.turned = false;
    aka_np_text_restart();
}

static void on_enter(void)
{
    restart();
    aka_np_port_visible(true);
}

static void on_leave(void)
{
    aka_bands_listen(false);
    aka_np_port_visible(false);
}

// FNV-1a over the title and the length; never 0.
static uint32_t track_of(const aka_np_view_t *view)
{
    uint32_t hash = 2166136261u ^ view->session.duration_ms;
    for (const char *at = view->title; *at != '\0'; at++) {
        hash = (hash ^ (uint8_t)*at) * 16777619u;
    }
    return hash | 1u;
}

// Notes when the track and the pause that are shown began.
static void follow(const aka_np_view_t *view, uint32_t now)
{
    const uint32_t track = track_of(view);
    if (track != screen.track) {
        screen.track = track;
        screen.track_ms = now;
    }
    if (view->session.state == AKA_SESSION_PAUSED && screen.state != AKA_SESSION_PAUSED) {
        screen.paused_ms = now;
    }
    screen.state = view->session.state;
}

// Whether the knob was turned a moment ago; asks for the picture after that.
static bool volume_up(uint32_t now)
{
    const int32_t left = (int32_t)(screen.volume_until_ms - now);
    screen.volume = screen.volume && left > 0;
    if (screen.volume) {
        aka_ui_redraw_in((uint32_t)left);
    }
    return screen.volume;
}

// The times of a paused track blink while pictures may move.
static bool blink_hides(uint32_t now)
{
    const uint32_t at = (now - screen.paused_ms) % BLINK_MS;
    aka_ui_redraw_in(at < BLINK_SHOWN_MS ? BLINK_SHOWN_MS - at : BLINK_MS - at);
    return at >= BLINK_SHOWN_MS;
}

// The clocks of one picture. `turns`: reels or letters move in it.
static aka_np_frame_t frame_of(const aka_np_view_t *view, uint32_t now, bool volume)
{
    const bool loud = aka_look() == AKA_LOOK_LOUD;
    const bool playing = view->session.state == AKA_SESSION_PLAYING;
    const bool paused = view->session.state == AKA_SESSION_PAUSED;
    const bool may_move = aka_ui_may_move();
    const bool track_shown = !volume && !screen.card && (playing || paused);
    const bool turns = track_shown && playing && may_move;
    aka_np_frame_t frame = {.card = screen.card, .volume = volume, .moves = turns && loud};

    if (turns) {
        const uint32_t gap = now - screen.drawn_ms;
        if (screen.turned && gap <= REEL_GAP_MS) {
            screen.reel_ms += gap;
        }
        aka_ui_redraw_in(AKA_NP_FRAME_MS);
        frame.low_hides = view->battery_percent != AKA_SOC_UNKNOWN
                          && view->battery_percent < AKA_NP_BATTERY_LOW
                          && now % LOW_BLINK_MS >= LOW_SHOWN_MS;
    }
    // Playing without moving, the port draws when the position's second changes.
    // Some sources never report one: then the screen asks for itself.
    if (playing && !turns) {
        aka_ui_redraw_in(POSITION_WAIT_MS);
    }
    screen.turned = turns;
    screen.drawn_ms = now;
    frame.reel_ms = screen.reel_ms;
    frame.times_hide = track_shown && paused && may_move && blink_hides(now);
    frame.facts = (now - screen.track_ms) % FACTS_TURN_MS > FACTS_FROM_MS;
    // The bottom line takes turns also while paused.
    if (track_shown && paused && loud) {
        aka_ui_redraw_in(SECOND_MS);
    }
    // A long line: every step while playing and moving; while playing without
    // moving, with the picture that each second of the track brings.
    aka_np_text_pace(playing && may_move ? AKA_NP_PACE_SMOOTH
                     : playing           ? AKA_NP_PACE_GIVEN
                                         : AKA_NP_PACE_SECOND);
    aka_bands_listen(frame.moves);
    if (frame.moves) {
        aka_bands_levels(frame.levels);
    }
    return frame;
}

static void draw(void)
{
    static aka_np_view_t view; // too large for the UI task's stack
    aka_np_view_gather(&view);
    const uint32_t now = aka_ui_now_ms();
    follow(&view, now);
    const aka_np_frame_t frame = frame_of(&view, now, volume_up(now));
    aka_np_draw(&view, &frame);
}

void aka_np_screen_reset(void)
{
    memset(&screen, 0, sizeof(screen));
    restart();
}

static const aka_screen_ops_t NOW_OPS = {
    .on_enter = on_enter,
    .on_leave = on_leave,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(now, NOW_OPS);
_Static_assert(sizeof(AKA_NP_SCREEN) == sizeof("now"), "the name the port shows");
