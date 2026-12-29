// The screen "sleeptimer" with its menu entry, which shows the time that is
// left, and the screen "ringing", which is up while an alarm sounds or is
// snoozed. Plain C, tested on the host.
//
//   ringing: any key snoozes (aka_clock sees the keys itself), a held knob stops
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "aka_look.h"
#include "aka_screen_alarm_priv.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"

#define MENU_ORDER 40
#define TITLE_BYTES 16
#define HINT_BYTES 56
#define OFF_ROW 0
#define TRACK_ROW 8
#define POWER_ROW 9
#define ITEMS 10
#define S_PER_MIN 60u
// The time that is left goes down by about a minute from one change to the
// next; a larger step is a new timer.
#define NEW_TIMER_STEP_S 90u

static const char *TAG = "sleep";

// Of the rows from 1 on.
static const uint16_t MINUTES[TRACK_ROW] = {0, 5, 15, 30, 45, 60, 90, 120};

static const char *const NAMES[POWER_ROW] = {"Off",    "5 min",  "15 min",  "30 min",      "45 min",
                                             "60 min", "90 min", "120 min", "End of track"};
// The list value holds the selection only; the kit draws the rows.
static const char *const NO_ITEMS[] = {""};

// How long the running timer was set for and how much was left of it, for the
// progress; 0 without one. Any task.
static atomic_uint timer_total_s;
static atomic_uint timer_left_s;

// The UI task's.
static aka_list_t list;
static bool timer_shown; // the running timer covers the choices
static bool ring_visible;
static bool back_is_the_alarms; // the UI task only
static bool loaded;

// The menu reads it where it is; its last byte stays 0.
static char menu_title[TITLE_BYTES] = "Sleep timer";

static unsigned minutes_left(const aka_clock_status_t *status)
{
    return (unsigned)((status->sleep_left_s + S_PER_MIN - 1) / S_PER_MIN);
}

static void set_menu_title(const aka_clock_status_t *status)
{
    char title[TITLE_BYTES] = {0};
    if (status->sleep == AKA_CLOCK_SLEEP_TIMED) {
        snprintf(title, sizeof(title), "Sleep %u min", minutes_left(status) % 1000u);
    } else if (status->sleep == AKA_CLOCK_SLEEP_TRACK) {
        snprintf(title, sizeof(title), "Sleep: track");
    } else {
        snprintf(title, sizeof(title), "Sleep timer");
    }
    memcpy(menu_title, title, TITLE_BYTES - 1);
}

static void follow_timer(const aka_clock_status_t *status)
{
    const unsigned left = status->sleep == AKA_CLOCK_SLEEP_TIMED ? (unsigned)status->sleep_left_s
                                                                 : 0u;
    const unsigned before = atomic_exchange(&timer_left_s, left);
    if (left == 0 || before == 0 || left > before || before - left > NEW_TIMER_STEP_S) {
        atomic_store(&timer_total_s, left);
    }
}

void aka_screen_alarm_changed(void)
{
    const aka_clock_status_t status = aka_clock_status();
    follow_timer(&status);
    set_menu_title(&status);
    aka_ui_redraw();
}

// ---------------- the sleep timer ----------------

static void sleep_enter(void)
{
    if (!loaded) {
        list = aka_list_init(NO_ITEMS, ITEMS, 1, AKA_LCD_FONT_6X8);
        loaded = true;
    }
    timer_shown = aka_clock_status().sleep != AKA_CLOCK_SLEEP_OFF;
}

static void choose(int row)
{
    esp_err_t err = ESP_OK;
    if (row == POWER_ROW) {
        err = aka_screen_alarm_port_set_sleep_power_off(!aka_screen_alarm_port_sleep_power_off());
        if (err != ESP_OK) {
            (void)aka_ui_toast("Not saved");
        }
        return;
    }
    if (row == OFF_ROW) {
        aka_clock_sleep_cancel();
    } else if (row == TRACK_ROW) {
        err = aka_clock_sleep_track();
    } else {
        err = aka_clock_sleep_minutes(MINUTES[row]);
        if (err == ESP_OK) {
            atomic_store(&timer_total_s, MINUTES[row] * S_PER_MIN);
        }
    }
    if (err == ESP_ERR_NOT_SUPPORTED) {
        (void)aka_ui_toast("No end of track");
    } else if (err != ESP_OK) {
        ESP_LOGW(TAG, "rc=%s", esp_err_to_name(err));
        (void)aka_ui_toast("Nothing plays");
    } else {
        (void)aka_ui_toast(row == OFF_ROW ? "Sleep timer off" : "Sleep timer set");
        (void)aka_ui_pop();
    }
}

// The keys do the same whether the choices or the running timer are on the
// screen; a turn brings the choices.
static bool sleep_event(const aka_event_key_t *key)
{
    const int steps = aka_list_steps(key);
    if (steps != 0) {
        timer_shown = false;
        list = aka_list_scroll(list, steps);
    } else if (key->key == AKA_KEY_ENC && key->action == AKA_KEY_PUSH) {
        timer_shown = false;
        choose(aka_list_selected(list));
    } else {
        return false;
    }
    aka_ui_redraw();
    return true;
}

// What a push does: it takes this choice. On the last one it does not switch
// anything off, it changes whether the timer does at its end.
static const char *chosen_name(void)
{
    const int row = aka_list_selected(list);
    if (row >= 0 && row < POWER_ROW) {
        return NAMES[row];
    }
    return aka_screen_alarm_port_sleep_power_off() ? "set Power off to no" : "set Power off to yes";
}

// What runs now, then the choices.
static aka_look_row_t sleep_row(int index, void *ctx)
{
    const char *now = ctx;
    if (index == 0) {
        return (aka_look_row_t){.label = "Timer", .value = now};
    }
    if (index - 1 == POWER_ROW) {
        return (aka_look_row_t){.label = "Power off",
                                .value = aka_screen_alarm_port_sleep_power_off() ? "yes" : "no"};
    }
    return (aka_look_row_t){.label = NAMES[index - 1]};
}

// With what a push does, as the choices are not on the screen.
static void draw_timer(const aka_clock_status_t *status)
{
    char hint[HINT_BYTES];
    if (status->sleep == AKA_CLOCK_SLEEP_TRACK) {
        snprintf(hint, sizeof(hint), "At end of track - push: %s", chosen_name());
        aka_look_notice(AKA_LOOK_ICON_SLEEP, "Sleep", hint);
        return;
    }
    const unsigned left = (unsigned)status->sleep_left_s;
    unsigned total = atomic_load(&timer_total_s);
    total = total < left ? left : total;
    snprintf(hint, sizeof(hint), "%u min left - push: %s", minutes_left(status) % 1000u,
             chosen_name());
    aka_look_progress("Sleep", hint, total > 0 ? (int)((total - left) * 100u / total) : 0);
}

static void sleep_draw(void)
{
    const aka_clock_status_t status = aka_clock_status();
    if (timer_shown && status.sleep != AKA_CLOCK_SLEEP_OFF) {
        draw_timer(&status);
        return;
    }
    char now[TITLE_BYTES] = "off";
    if (status.sleep == AKA_CLOCK_SLEEP_TIMED) {
        snprintf(now, sizeof(now), "%u min", minutes_left(&status) % 1000u);
    } else if (status.sleep == AKA_CLOCK_SLEEP_TRACK) {
        snprintf(now, sizeof(now), "track");
    }
    aka_look_rows(&(aka_look_list_t){.count = ITEMS + 1,
                                     .selected = aka_list_selected(list) + 1,
                                     .row = sleep_row,
                                     .ctx = now,
                                     .values = true});
}

static const aka_screen_ops_t SLEEP_OPS = {
    .on_enter = sleep_enter, .on_event = sleep_event, .draw = sleep_draw};

AKA_SCREEN(sleeptimer, SLEEP_OPS);
AKA_MENU_ITEM(menu_title, sleeptimer, MENU_ORDER);

// ---------------- the alarm that rings ----------------

// The ring screen goes with the alarm: now if it is visible, else when it is
// come back to.
void aka_screen_alarm_close_ring(void)
{
    if (ring_visible && aka_clock_status().ring == AKA_CLOCK_RING_OFF) {
        (void)aka_ui_pop();
    }
}

static void ring_enter(void)
{
    ring_visible = true;
    back_is_the_alarms = false;
    aka_screen_alarm_close_ring();
}

static void ring_leave(void)
{
    ring_visible = false;
}

static bool ring_event(const aka_event_key_t *key)
{
    const aka_clock_ring_t ring = aka_clock_status().ring;
    // A press of MX4 that began while it rang snoozes, and closes nothing: the
    // clock has already snoozed by the time its release arrives here.
    if (key->key == AKA_KEY_MX4) {
        const bool alarms = back_is_the_alarms;
        if (key->action == AKA_KEY_PRESS) {
            back_is_the_alarms = ring == AKA_CLOCK_RING_STARTING || ring == AKA_CLOCK_RING_ON;
        } else if (key->action == AKA_KEY_RELEASE && alarms) {
            back_is_the_alarms = false;
            return true;
        }
    }
    if (ring == AKA_CLOCK_RING_STARTING || ring == AKA_CLOCK_RING_ON) {
        return true; // every key is the alarm's
    }
    if (ring == AKA_CLOCK_RING_SNOOZED && key->key == AKA_KEY_ENC) {
        if (key->action == AKA_KEY_LONG) {
            aka_clock_stop(); // its listener closes this screen
            (void)aka_ui_toast("Alarm stopped");
        }
        return true;
    }
    return false;
}

// A line in the middle of the screen.
static void centred(const char *text, int y, aka_ink_t ink)
{
    aka_type_mini(text, (AKA_LCD_WIDTH - aka_type_mini_width(text)) / 2, y, ink);
}

// The time as a poster, or how long the snooze still lasts, and what the keys do.
static void ring_draw(void)
{
    const aka_clock_status_t status = aka_clock_status();
    if (status.ring == AKA_CLOCK_RING_STARTING || status.ring == AKA_CLOCK_RING_ON) {
        aka_ui_no_toast(); // the alarm is on top of everything
    }
    const bool snoozed = status.ring == AKA_CLOCK_RING_SNOOZED;
    const char *title = snoozed ? "Snooze" : "Alarm";
    char time[TITLE_BYTES];
    if (snoozed) {
        snprintf(time, sizeof(time), "%u:%02u", (unsigned)(status.snooze_left_s / S_PER_MIN) % 100u,
                 (unsigned)(status.snooze_left_s % S_PER_MIN));
    } else {
        snprintf(time, sizeof(time), "%u:%02u", status.ring_hour % 24u, status.ring_minute % 60u);
    }
    char snooze[HINT_BYTES];
    snprintf(snooze, sizeof(snooze), "snooze %d min", AKA_CLOCK_SNOOZE_MIN);
    if (aka_look() == AKA_LOOK_LOUD) {
        centred(title, 1, AKA_INK_DARK);
        aka_look_poster(2, 7, 80, 22, time);
        if (!snoozed) {
            char any[HINT_BYTES + 12];
            snprintf(any, sizeof(any), "Any key: %s", snooze);
            centred(any, 31, AKA_INK_DARK);
        }
        aka_type_rect(0, 38, AKA_LCD_WIDTH, 10, AKA_INK_DARK);
        centred("Hold knob: stop", 41, AKA_INK_CLEAR);
        return;
    }
    aka_type_box(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT, AKA_INK_DARK); // a frame
    aka_type_box(3, 3, 78, 42, AKA_INK_CLEAR);
    centred(title, 4, AKA_INK_DARK);
    aka_look_poster(6, 10, 72, 14, time);
    aka_type_rect(3, 25, 78, 1, AKA_INK_DARK);
    if (!snoozed) {
        centred("Any key:", 27, AKA_INK_DARK);
        centred(snooze, 33, AKA_INK_DARK);
    }
    centred("Hold knob: stop", snoozed ? 33 : 39, AKA_INK_DARK);
}

static const aka_screen_ops_t RING_OPS = {
    .on_enter = ring_enter, .on_leave = ring_leave, .on_event = ring_event, .draw = ring_draw};

AKA_SCREEN(ringing, RING_OPS);
