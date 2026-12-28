// The alarm, sleep timer and ring screens on the real UI and display driver,
// over a fake clock component (ticket 050, FR-1 to FR-4; eval.md E-7).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_screen_alarm_priv.h"
#include "fake_ui.h"
#include "unity.h"

static struct {
    aka_clock_alarm_t alarms[AKA_CLOCK_ALARMS];
    aka_clock_status_t status;
    int saves;
    int saved_slot;
    esp_err_t save_error;
    uint32_t minutes;
    int tracks;
    int cancels;
    int stops;
    bool power_off;
    int auto_off;
    char zone[AKA_SCREEN_ALARM_ZONE_MAX];
    int allocations;
} fake;

aka_clock_status_t aka_clock_status(void) { return fake.status; }

esp_err_t aka_clock_alarm_get(size_t index, aka_clock_alarm_t *out)
{
    *out = fake.alarms[index];
    return ESP_OK;
}

esp_err_t aka_clock_alarm_set(size_t index, const aka_clock_alarm_t *alarm)
{
    fake.saves++;
    fake.saved_slot = (int)index;
    if (fake.save_error == ESP_OK) {
        fake.alarms[index] = *alarm;
    }
    return fake.save_error;
}

esp_err_t aka_clock_sleep_minutes(uint32_t minutes)
{
    fake.minutes = minutes;
    return ESP_OK;
}

esp_err_t aka_clock_sleep_track(void)
{
    fake.tracks++;
    return ESP_ERR_INVALID_STATE;
}

void aka_clock_sleep_cancel(void) { fake.cancels++; }
// As the real one: the listener is told before it returns.
void aka_clock_stop(void)
{
    fake.stops++;
    fake.status.ring = AKA_CLOCK_RING_OFF;
    aka_screen_alarm_close_ring();
}

void *aka_screen_alarm_port_alloc(size_t bytes)
{
    fake.allocations++;
    return malloc(bytes);
}

void aka_screen_alarm_port_free(void *memory)
{
    fake.allocations -= memory != NULL ? 1 : 0;
    free(memory);
}

size_t aka_screen_alarm_port_sources(aka_screen_source_t *out, size_t max)
{
    (void)max;
    strcpy(out[0], "last");
    strcpy(out[1], "radio:News");
    strcpy(out[2], "/sdcard/Playlists/Morning.m3u8");
    return 3;
}

void aka_screen_alarm_port_zone(char *out, size_t size) { snprintf(out, size, "%s", fake.zone); }

esp_err_t aka_screen_alarm_port_set_zone(const char *zone)
{
    snprintf(fake.zone, sizeof(fake.zone), "%s", zone);
    return ESP_OK;
}

int aka_screen_alarm_port_auto_off_min(void) { return fake.auto_off; }
bool aka_screen_alarm_port_sleep_power_off(void) { return fake.power_off; }

esp_err_t aka_screen_alarm_port_set_sleep_power_off(bool on)
{
    fake.power_off = on;
    return ESP_OK;
}

static const char *top(void)
{
    return fake_ui.ui.stack[fake_ui.ui.depth - 1]->name;
}

static void show(const char *name)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show(name));
    fake_ui_pump();
}

static void turn(int steps) { fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, steps); }
static void push(void) { fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0); }

static void back(void)
{
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
}

void setUp(void)
{
    memset(&fake, 0, sizeof(fake));
    strcpy(fake.zone, "UTC0");
    fake.status.time_set = true;
    fake_ui_start();
}

void tearDown(void) {}

// ---------------- the alarm screen ----------------

static void test_says_that_it_needs_power(void)
{
    fake.alarms[0] = (aka_clock_alarm_t){.used = true, .on = true, .hour = 7, .days = 0x3E,
                                         .volume = 30, .source = "last"};
    show("alarm");
    fake_ui_assert_golden("alarm_screen.txt");
}

static void test_a_new_alarm_is_saved_on_the_way_back(void)
{
    show("alarm");
    push();    // the first, empty slot
    turn(1);   // Hour
    push();
    turn(1);   // 08
    push();
    turn(3);   // From
    push();
    turn(1);   // r:News
    push();
    TEST_ASSERT_EQUAL(0, fake.saves);
    back();
    TEST_ASSERT_EQUAL(1, fake.saves);
    TEST_ASSERT_EQUAL(0, fake.saved_slot);
    TEST_ASSERT_TRUE(fake.alarms[0].on);
    TEST_ASSERT_EQUAL(8, fake.alarms[0].hour);
    TEST_ASSERT_EQUAL(30, fake.alarms[0].volume);
    TEST_ASSERT_EQUAL_STRING("radio:News", fake.alarms[0].source);
    TEST_ASSERT_EQUAL_STRING("alarm", top()); // MX4 closed the alarm, not the screen
    back();
    TEST_ASSERT_EQUAL_STRING("home", top());
    TEST_ASSERT_EQUAL(0, fake.allocations);
}

static void test_looking_does_not_save(void)
{
    show("alarm");
    push();
    back();
    TEST_ASSERT_EQUAL(0, fake.saves);
}

static void test_the_time_zone_row(void)
{
    show("alarm");
    turn(3);
    push();
    turn(1);
    push();
    TEST_ASSERT_EQUAL_STRING("GMT0BST,M3.5.0/1,M10.5.0", fake.zone);
    turn(-1); // the knob chooses rows again
    push();
    TEST_ASSERT_EQUAL_STRING("alarm", top());
}

// ---------------- the sleep timer ----------------

static void test_menu_title_shows_what_is_left(void)
{
    const aka_menu_item_t *items[8];
    const int count = aka_menu_items(items, 8);
    const char *title = NULL;
    for (int i = 0; i < count; i++) {
        title = strcmp(items[i]->screen, "sleeptimer") == 0 ? items[i]->title : title;
    }
    TEST_ASSERT_EQUAL_STRING("Sleep timer", title);
    fake.status.sleep = AKA_CLOCK_SLEEP_TIMED;
    fake.status.sleep_left_s = 29 * 60 + 1;
    aka_screen_alarm_changed();
    TEST_ASSERT_EQUAL_STRING("Sleep 30 min", title);
    fake.status.sleep = AKA_CLOCK_SLEEP_TRACK;
    aka_screen_alarm_changed();
    TEST_ASSERT_EQUAL_STRING("Sleep: track", title);
    fake.status.sleep = AKA_CLOCK_SLEEP_OFF;
    aka_screen_alarm_changed();
    TEST_ASSERT_EQUAL_STRING("Sleep timer", title);
}

static void test_choosing_a_time(void)
{
    show("sleeptimer");
    turn(1);
    push(); // 5 min
    TEST_ASSERT_EQUAL(5, fake.minutes);
    TEST_ASSERT_EQUAL_STRING("home", top());
    show("sleeptimer"); // the selection stays
    turn(6);
    push(); // 120 min
    TEST_ASSERT_EQUAL(120, fake.minutes);
    show("sleeptimer");
    turn(2);
    push(); // power off
    TEST_ASSERT_TRUE(fake.power_off);
    TEST_ASSERT_EQUAL_STRING("sleeptimer", top());
}

// ---------------- the ring screen ----------------

static void test_ringing_takes_every_key(void)
{
    fake.status.ring = AKA_CLOCK_RING_ON;
    fake.status.ring_hour = 7;
    show("ringing");
    back();
    turn(1);
    push();
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_LONG, 0);
    TEST_ASSERT_EQUAL_STRING("ringing", top());
    TEST_ASSERT_EQUAL(0, fake.stops); // aka_clock sees the keys itself
}

static void test_a_held_knob_stops_a_snooze(void)
{
    fake.status.ring = AKA_CLOCK_RING_SNOOZED;
    fake.status.snooze_left_s = 540;
    show("alarm");
    show("ringing");
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_LONG, 0);
    TEST_ASSERT_EQUAL(1, fake.stops);
    TEST_ASSERT_EQUAL_STRING("alarm", top()); // one screen closed, not two
}

static void test_the_press_that_snoozes_keeps_the_screen(void)
{
    fake.status.ring = AKA_CLOCK_RING_ON;
    show("ringing");
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake.status.ring = AKA_CLOCK_RING_SNOOZED; // the clock task is first
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
    TEST_ASSERT_EQUAL_STRING("ringing", top());
    back(); // a second press leaves
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void test_the_alarm_screen_stops_a_snooze(void)
{
    fake.status.ring = AKA_CLOCK_RING_SNOOZED;
    show("alarm");
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_LONG, 0);
    TEST_ASSERT_EQUAL(1, fake.stops);
    TEST_ASSERT_EQUAL_STRING("alarm", top());
}

static void test_the_ring_screen_leaves_with_the_alarm(void)
{
    fake.status.ring = AKA_CLOCK_RING_ON;
    show("ringing");
    fake.status.ring = AKA_CLOCK_RING_OFF;
    aka_screen_alarm_close_ring();
    fake_ui_pump();
    TEST_ASSERT_EQUAL_STRING("home", top());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_says_that_it_needs_power);
    RUN_TEST(test_a_new_alarm_is_saved_on_the_way_back);
    RUN_TEST(test_looking_does_not_save);
    RUN_TEST(test_the_time_zone_row);
    RUN_TEST(test_menu_title_shows_what_is_left);
    RUN_TEST(test_choosing_a_time);
    RUN_TEST(test_ringing_takes_every_key);
    RUN_TEST(test_a_held_knob_stops_a_snooze);
    RUN_TEST(test_the_press_that_snoozes_keeps_the_screen);
    RUN_TEST(test_the_alarm_screen_stops_a_snooze);
    RUN_TEST(test_the_ring_screen_leaves_with_the_alarm);
    return UNITY_END();
}
