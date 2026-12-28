// The screen "sleeptimer" with its menu entry, which shows the time that is
// left, and the screen "ringing", which is up while an alarm sounds or is
// snoozed. Plain C, tested on the host.
//
//   ringing: any key snoozes (aka_clock sees the keys itself), a held knob stops
#include <stdio.h>
#include <string.h>

#include "aka_screen_alarm_priv.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"

#define MENU_ORDER 40
#define ROW(n) (AKA_UI_ROW_PIXELS * (n))
#define TITLE_BYTES 16
#define ROWS 5
#define OFF_ROW 0
#define TRACK_ROW 8
#define POWER_ROW 9
#define ITEMS 10
#define S_PER_MIN 60u

static const char *TAG = "sleep";

// Of the rows from 1 on.
static const uint16_t MINUTES[TRACK_ROW] = {0, 5, 15, 30, 45, 60, 90, 120};

// The UI task's.
static const char *items[ITEMS] = {"Off",    "5 min",  "15 min",  "30 min",       "45 min",
                                   "60 min", "90 min", "120 min", "End of track", "Power off: no"};
static aka_list_t list;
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

void aka_screen_alarm_changed(void)
{
    const aka_clock_status_t status = aka_clock_status();
    set_menu_title(&status);
    aka_ui_redraw();
}

// ---------------- the sleep timer ----------------

static void power_row(void)
{
    items[POWER_ROW] = aka_screen_alarm_port_sleep_power_off() ? "Power off: yes" : "Power off: no";
}

static void sleep_enter(void)
{
    power_row();
    if (!loaded) {
        list = aka_list_init(items, ITEMS, ROWS, AKA_LCD_FONT_6X8);
        loaded = true;
    }
}

static void choose(int row)
{
    esp_err_t err = ESP_OK;
    if (row == POWER_ROW) {
        err = aka_screen_alarm_port_set_sleep_power_off(!aka_screen_alarm_port_sleep_power_off());
        power_row();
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

static bool sleep_event(const aka_event_key_t *key)
{
    const int steps = aka_list_steps(key);
    if (steps != 0) {
        list = aka_list_scroll(list, steps);
    } else if (key->key == AKA_KEY_ENC && key->action == AKA_KEY_PUSH) {
        choose(aka_list_selected(list));
    } else {
        return false;
    }
    aka_ui_redraw();
    return true;
}

static void sleep_draw(void)
{
    const aka_clock_status_t status = aka_clock_status();
    char left[TITLE_BYTES] = "off";
    if (status.sleep == AKA_CLOCK_SLEEP_TIMED) {
        snprintf(left, sizeof(left), "%u min", minutes_left(&status) % 1000u);
    } else if (status.sleep == AKA_CLOCK_SLEEP_TRACK) {
        snprintf(left, sizeof(left), "track");
    }
    aka_ui_header(0, "SLEEP", left);
    aka_list_draw(list, ROW(1));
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

static void ring_draw(void)
{
    const aka_clock_status_t status = aka_clock_status();
    char title[TITLE_BYTES];
    char right[TITLE_BYTES] = "";
    if (status.ring == AKA_CLOCK_RING_SNOOZED) {
        snprintf(title, sizeof(title), "SNOOZE");
        snprintf(right, sizeof(right), "%u:%02u",
                 (unsigned)(status.snooze_left_s / S_PER_MIN) % 100u,
                 (unsigned)(status.snooze_left_s % S_PER_MIN));
    } else {
        snprintf(title, sizeof(title), "ALARM %02u:%02u", status.ring_hour % 24u,
                 status.ring_minute % 60u);
    }
    aka_ui_header(0, title, right[0] != '\0' ? right : NULL);
    if (status.ring == AKA_CLOCK_RING_SNOOZED) {
        aka_lcd_text(0, ROW(2), AKA_LCD_FONT_6X8, "Hold knob:");
        aka_lcd_text(0, ROW(3), AKA_LCD_FONT_6X8, "stop");
        return;
    }
    aka_lcd_text(0, ROW(1), AKA_LCD_FONT_6X8, "Any key:");
    aka_lcd_text(0, ROW(2), AKA_LCD_FONT_6X8, "snooze 9 min");
    aka_lcd_text(0, ROW(4), AKA_LCD_FONT_6X8, "Hold knob:");
    aka_lcd_text(0, ROW(5), AKA_LCD_FONT_6X8, "stop");
}

static const aka_screen_ops_t RING_OPS = {
    .on_enter = ring_enter, .on_leave = ring_leave, .on_event = ring_event, .draw = ring_draw};

AKA_SCREEN(ringing, RING_OPS);
