// The sleep timer and the alarm clock of ticket 050 with a fake clock: eval.md
// E-1 (sleep), E-3 (alarm, snooze, stop) and E-8 (daylight saving).
#include <string.h>

#include "fake_engine.h"
#include "unity.h"

#define UTC "UTC0"
#define CET "CET-1CEST,M3.5.0,M10.5.0/3"
#define TUESDAY_0659 "2026-11-03 06:59:00" // a Tuesday
#define TRACK "/sdcard/a.flac"
#define SEC 1000u
#define MIN (60u * SEC)

static aka_clock_ring_t ring(void)
{
    return aka_clock_core_status().ring;
}

void setUp(void) {}
void tearDown(void) {}

// ---------------- the sleep timer (E-1) ----------------

static void playing(void)
{
    fake.player = (aka_clock_player_t){.state = AKA_CLOCK_PLAYING, .duration_ms = 600 * SEC};
}

static void test_fade_levels(void)
{
    fake_start(UTC, TUESDAY_0659);
    playing();
    fake.volume = 40;
    TEST_ASSERT_EQUAL(ESP_OK, aka_clock_core_sleep_minutes(5));
    fake_run_ms(4 * MIN + 30 * SEC);
    TEST_ASSERT_EQUAL(40, fake.volume);
    fake_run_ms(15 * SEC);
    TEST_ASSERT_EQUAL(20, fake.volume);
    TEST_ASSERT_EQUAL_STRING("Sleep: fading out", fake.toast);
    TEST_ASSERT_EQUAL(0, fake.pauses);
    fake_run_ms(15 * SEC);
    TEST_ASSERT_EQUAL(0, fake.volume);
    fake_run_ms(SEC / 2); // the timer began a moment after the tick
    TEST_ASSERT_EQUAL(1, fake.pauses);
    TEST_ASSERT_EQUAL(AKA_CLOCK_SLEEP_OFF, aka_clock_core_status().sleep);
    fake_run_ms(2 * SEC);
    TEST_ASSERT_EQUAL(40, fake.volume); // back, while paused
    TEST_ASSERT_EQUAL(0, fake.power_offs);
}

static void test_stops_at_line(void)
{
    fake_start(UTC, TUESDAY_0659);
    char line[64];
    aka_clock_core_sleep_line(line, sizeof(line));
    TEST_ASSERT_EQUAL_STRING("sleep: off", line);
    TEST_ASSERT_EQUAL(ESP_OK, aka_clock_core_sleep_minutes(1));
    aka_clock_core_sleep_line(line, sizeof(line));
    TEST_ASSERT_EQUAL_STRING("sleep: stops at 07:00:00", line);
}

static void test_minutes_range(void)
{
    fake_start(UTC, TUESDAY_0659);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_clock_core_sleep_minutes(0));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_clock_core_sleep_minutes(181));
    TEST_ASSERT_EQUAL(ESP_OK, aka_clock_core_sleep_minutes(180));
    TEST_ASSERT_EQUAL(180 * 60, aka_clock_core_status().sleep_left_s);
}

static void test_volume_change_ends_the_timer(void)
{
    fake_start(UTC, TUESDAY_0659);
    playing();
    fake.volume = 40;
    TEST_ASSERT_EQUAL(ESP_OK, aka_clock_core_sleep_minutes(1));
    fake_run_ms(45 * SEC);
    fake.volume = 55; // the knob
    fake_run_ms(30 * SEC);
    TEST_ASSERT_EQUAL(55, fake.volume);
    TEST_ASSERT_EQUAL(0, fake.pauses);
    TEST_ASSERT_EQUAL(AKA_CLOCK_SLEEP_OFF, aka_clock_core_status().sleep);
}

static void test_end_of_track(void)
{
    fake_start(UTC, TUESDAY_0659);
    playing();
    fake.player.duration_ms = 60 * SEC;
    fake.volume = 40;
    TEST_ASSERT_EQUAL(ESP_OK, aka_clock_core_sleep_track());
    fake_run_ms(29 * SEC);
    TEST_ASSERT_EQUAL(40, fake.volume);
    fake_run_ms(16 * SEC);
    TEST_ASSERT_INT_WITHIN(1, 20, fake.volume);
    fake_run_ms(14 * SEC);
    TEST_ASSERT_EQUAL(0, fake.pauses);
    fake.player.position_ms = 0; // the next track is heard
    aka_clock_core_track_changed();
    TEST_ASSERT_EQUAL(1, fake.pauses);
    fake_run_ms(2 * SEC);
    TEST_ASSERT_EQUAL(40, fake.volume);
}

static void test_next_track_seen_before_its_event(void)
{
    fake_start(UTC, TUESDAY_0659);
    playing();
    fake.player.duration_ms = 40 * SEC;
    fake.volume = 40;
    TEST_ASSERT_EQUAL(ESP_OK, aka_clock_core_sleep_track());
    fake_run_ms(39 * SEC);
    fake.player.position_ms = 0;
    fake_run_ms(SEC / 2);
    TEST_ASSERT_EQUAL(1, fake.pauses);
    TEST_ASSERT_LESS_THAN(3, fake.volume); // not loud before the pause
}

static void test_a_skip_is_not_the_end(void)
{
    fake_start(UTC, TUESDAY_0659);
    playing();
    TEST_ASSERT_EQUAL(ESP_OK, aka_clock_core_sleep_track());
    fake_run_ms(5 * SEC);
    fake.player.position_ms = 0;
    aka_clock_core_track_changed();
    fake_run_ms(5 * SEC);
    TEST_ASSERT_EQUAL(0, fake.pauses);
    TEST_ASSERT_EQUAL(AKA_CLOCK_SLEEP_TRACK, aka_clock_core_status().sleep);
}

static void test_end_of_track_needs_an_end(void)
{
    fake_start(UTC, TUESDAY_0659);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_clock_core_sleep_track());
    playing();
    fake.player.duration_ms = 0;
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_SUPPORTED, aka_clock_core_sleep_track());
}

static void test_power_off_after(void)
{
    fake_start(UTC, TUESDAY_0659);
    playing();
    fake.power_off_setting = true;
    TEST_ASSERT_EQUAL(ESP_OK, aka_clock_core_sleep_minutes(1));
    fake_run_ms(MIN);
    TEST_ASSERT_EQUAL(0, fake.power_offs);
    fake_run_ms(5 * SEC);
    TEST_ASSERT_EQUAL(1, fake.power_offs);
    TEST_ASSERT_EQUAL(45, fake.volume);
}

static void test_no_power_off_with_an_alarm_set(void)
{
    fake_start(UTC, "2026-11-03 01:00:00");
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    playing();
    fake.power_off_setting = true;
    TEST_ASSERT_EQUAL(ESP_OK, aka_clock_core_sleep_minutes(1));
    fake_run_ms(2 * MIN);
    TEST_ASSERT_EQUAL(0, fake.power_offs);
    TEST_ASSERT_EQUAL_STRING("Alarm set, staying on", fake.toast);
}

// ---------------- the alarm (E-3) ----------------

static void test_fires_once_on_its_day(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_alarm(0, "07:00", "mon-fri", TRACK, 30);
    aka_clock_core_synced(); // or the chip is awake to fetch the time
    fake_run_ms(59 * SEC);
    TEST_ASSERT_EQUAL(0, fake.starts);
    TEST_ASSERT_FALSE(fake.awake);
    fake_run_ms(3 * SEC);
    TEST_ASSERT_EQUAL(1, fake.starts);
    TEST_ASSERT_EQUAL_STRING(TRACK, fake.started[0]);
    TEST_ASSERT_TRUE(fake.awake);
    TEST_ASSERT_EQUAL(1, fake.dac_ups);
    TEST_ASSERT_EQUAL(1, fake.ring_shows);
    TEST_ASSERT_EQUAL(AKA_CLOCK_RING_ON, ring());
    fake_key(AKA_KEY_ENC, AKA_KEY_LONG);
    fake_run_ms(5 * MIN);
    TEST_ASSERT_EQUAL(1, fake.starts);
}

static void test_not_on_another_day(void)
{
    fake_start(UTC, "2026-11-07 06:59:00"); // a Saturday
    fake_alarm(0, "07:00", "mon-fri", TRACK, 30);
    fake_run_ms(3 * MIN);
    TEST_ASSERT_EQUAL(0, fake.starts);
    TEST_ASSERT_EQUAL(fake_at("2026-11-09 07:00:00"), aka_clock_core_status().next_alarm);
}

static void test_starts_at_zero_and_fades_in(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake.volume = 90;
    fake_alarm(0, "07:00", "daily", TRACK, 60);
    fake_run_ms(MIN);
    TEST_ASSERT_EQUAL(0, fake.volume_at_start[0]);
    TEST_ASSERT_LESS_OR_EQUAL(2, fake.volume);
    fake_run_ms(30 * SEC);
    TEST_ASSERT_INT_WITHIN(2, 30, fake.volume);
    fake_run_ms(31 * SEC);
    TEST_ASSERT_EQUAL(60, fake.volume);
    TEST_ASSERT_EQUAL(60, fake.loudest); // never the 90 of before
}

static void test_snooze_fires_again(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    fake_run_ms(2 * MIN);
    fake_key(AKA_KEY_MX1, AKA_KEY_PRESS);
    TEST_ASSERT_EQUAL(AKA_CLOCK_RING_ON, ring()); // at the release
    fake_key(AKA_KEY_MX1, AKA_KEY_RELEASE);
    TEST_ASSERT_EQUAL(AKA_CLOCK_RING_SNOOZED, ring());
    TEST_ASSERT_EQUAL(1, fake.pauses);
    fake_run_ms(2 * SEC);
    TEST_ASSERT_FALSE(fake.awake);
    TEST_ASSERT_EQUAL(30, fake.volume); // the alarm's, not the louder one of before
    fake_run_ms(9 * MIN - 4 * SEC);
    TEST_ASSERT_EQUAL(1, fake.starts);
    fake_run_ms(4 * SEC);
    TEST_ASSERT_EQUAL(2, fake.starts);
    TEST_ASSERT_EQUAL(0, fake.volume_at_start[1]);
    TEST_ASSERT_EQUAL(AKA_CLOCK_RING_ON, ring());
}

static void test_turn_and_push_snooze(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    fake_run_ms(2 * MIN);
    fake_key(AKA_KEY_ENC, AKA_KEY_ROTATE);
    TEST_ASSERT_EQUAL(AKA_CLOCK_RING_SNOOZED, ring());
    fake_run_ms(9 * MIN + 2 * SEC);
    fake_key(AKA_KEY_ENC, AKA_KEY_PUSH);
    TEST_ASSERT_EQUAL(AKA_CLOCK_RING_SNOOZED, ring());
}

static void test_stop_cancels(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    fake_run_ms(90 * SEC);
    fake_key(AKA_KEY_ENC, AKA_KEY_LONG);
    TEST_ASSERT_EQUAL(AKA_CLOCK_RING_OFF, ring());
    TEST_ASSERT_EQUAL(1, fake.pauses);
    fake_run_ms(15 * MIN);
    TEST_ASSERT_EQUAL(1, fake.starts);
    TEST_ASSERT_FALSE(fake.awake);
}

static void test_stops_after_60_minutes(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    fake_run_ms(MIN + 59 * MIN);
    TEST_ASSERT_EQUAL(AKA_CLOCK_RING_ON, ring());
    fake_run_ms(2 * MIN);
    TEST_ASSERT_EQUAL(AKA_CLOCK_RING_OFF, ring());
    TEST_ASSERT_EQUAL(AKA_CLOCK_PAUSED, fake.player.state);
}

static void test_60_minutes_also_end_a_snooze(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    fake_run_ms(MIN + 55 * MIN);
    fake_key(AKA_KEY_ENC, AKA_KEY_PUSH);
    fake_run_ms(10 * MIN);
    TEST_ASSERT_EQUAL(AKA_CLOCK_RING_OFF, ring());
    TEST_ASSERT_EQUAL(1, fake.starts);
}

static void test_two_at_the_same_minute(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    fake_alarm(1, "07:00", "daily", "/sdcard/b.flac", 30);
    fake_run_ms(3 * MIN);
    TEST_ASSERT_EQUAL(1, fake.starts);
    TEST_ASSERT_EQUAL_STRING(TRACK, fake.started[0]);
}

static void test_off_alarm_is_quiet(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    fake.alarms[0].on = false;
    aka_clock_core_changed();
    fake_run_ms(3 * MIN);
    TEST_ASSERT_EQUAL(0, fake.starts);
}

// ---------------- fallbacks and headphones ----------------

static void test_missing_file_falls_back_to_last_then_tone(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake.failing = "/sdcard/";
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    fake_run_ms(MIN + 5 * SEC);
    TEST_ASSERT_EQUAL_STRING("last", fake.started[1]);
    TEST_ASSERT_EQUAL(AKA_CLOCK_RING_ON, ring());
    fake_key(AKA_KEY_ENC, AKA_KEY_LONG);
    fake.failing = "l"; // no last track either
    fake.alarms[0].minute = 5;
    snprintf(fake.alarms[0].source, sizeof(fake.alarms[0].source), "last");
    aka_clock_core_changed();
    fake_run_ms(5 * MIN);
    TEST_ASSERT_EQUAL_STRING("tone", fake.started[fake.starts - 1]);
    TEST_ASSERT_EQUAL(AKA_CLOCK_RING_ON, ring());
}

static void test_radio_without_sound_falls_back_after_30_s(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake.silent = "radio:";
    fake_alarm(0, "07:00", "daily", "radio:News", 30);
    fake_run_ms(MIN + 28 * SEC);
    TEST_ASSERT_EQUAL(1, fake.starts);
    fake_run_ms(5 * SEC);
    TEST_ASSERT_EQUAL(2, fake.starts);
    TEST_ASSERT_EQUAL_STRING("last", fake.started[1]);
    TEST_ASSERT_LESS_OR_EQUAL(30, fake.loudest);
}

static void test_a_source_that_ends_starts_again(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    fake_run_ms(MIN + 30 * SEC);
    fake.player.state = AKA_CLOCK_STOPPED;
    fake_run_ms(5 * SEC);
    TEST_ASSERT_EQUAL(2, fake.starts);
    TEST_ASSERT_EQUAL_STRING(TRACK, fake.started[1]);
    TEST_ASSERT_INT_WITHIN(3, 17, fake.volume_at_start[1]); // the fade goes on
}

static void test_waits_for_the_mode(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake.ready = false;
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    fake_run_ms(MIN + 5 * SEC);
    TEST_ASSERT_EQUAL(0, fake.starts);
    fake.ready = true;
    fake_run_ms(SEC);
    TEST_ASSERT_EQUAL(1, fake.starts);
}

static void test_a_lowered_volume_stays(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_alarm(0, "07:00", "daily", TRACK, 60);
    fake_run_ms(MIN + 40 * SEC);
    fake.volume = 10; // the headphone rules, the console
    fake_run_ms(MIN);
    TEST_ASSERT_EQUAL(10, fake.volume);
}

static void test_headphones_that_go_in_get_the_safe_level(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake.plug = 0;
    fake_alarm(0, "07:00", "daily", TRACK, 80);
    fake_run_ms(MIN + 90 * SEC);
    TEST_ASSERT_EQUAL(80, fake.volume); // nobody hears: gate of the headphones
    fake.plug = 1;
    fake_run_ms(2 * SEC);
    TEST_ASSERT_EQUAL(30, fake.volume);
    fake_key(AKA_KEY_ENC, AKA_KEY_LONG);
    fake_run_ms(2 * SEC);
    TEST_ASSERT_EQUAL(30, fake.volume);
}

static void test_a_dac_that_settles_is_no_new_plug(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake.plug = 0;
    fake_alarm(0, "07:00", "daily", TRACK, 80);
    fake_run_ms(MIN + SEC / 2);
    fake.plug = 1;
    fake_run_ms(70 * SEC);
    TEST_ASSERT_EQUAL(80, fake.volume);
}

// ---------------- the clock ----------------

static void test_fetches_the_time_once_a_day(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_run_ms(MIN);
    TEST_ASSERT_EQUAL(0, fake.wifi_ups); // no alarm, no Wi-Fi
    fake_alarm(0, "23:00", "daily", TRACK, 30);
    fake_run_ms(SEC);
    TEST_ASSERT_EQUAL(1, fake.wifi_ups);
    TEST_ASSERT_TRUE(fake.awake);
    aka_clock_core_synced();
    fake_run_ms(SEC);
    TEST_ASSERT_FALSE(fake.wifi);
    TEST_ASSERT_FALSE(fake.awake);
    fake.alarms[0].on = false;
    aka_clock_core_changed();
    fake.alarms[0].on = true;
    fake_run_ms(MIN);
    TEST_ASSERT_EQUAL(1, fake.wifi_ups);
    fake.now_ms += 24u * 60 * MIN;
    fake_run_ms(SEC);
    TEST_ASSERT_EQUAL(2, fake.wifi_ups);
    fake_run_ms(61 * SEC); // no answer
    TEST_ASSERT_FALSE(fake.wifi);
}

static void test_without_a_clock_nothing_fires(void)
{
    fake_start(UTC, "1970-01-02 06:59:00");
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    fake_run_ms(3 * MIN);
    TEST_ASSERT_EQUAL(0, fake.starts);
    TEST_ASSERT_FALSE(aka_clock_core_status().time_set);
}

static void test_a_clock_set_past_the_time_does_not_ring_late(void)
{
    fake_start(UTC, "2026-11-03 06:00:00");
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    fake.boot_wall += 2 * 60 * 60;
    fake_run_ms(MIN);
    TEST_ASSERT_EQUAL(0, fake.starts);
}

// ---------------- found in review ----------------

static void test_an_alarm_during_a_sleep_fade_is_not_louder_first(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    playing();
    fake.volume = 80;
    TEST_ASSERT_EQUAL(ESP_OK, aka_clock_core_sleep_minutes(1));
    fake_run_ms(45 * SEC); // fading
    fake.loudest = fake.volume;
    const int heard = fake.volume;
    fake_run_ms(30 * SEC);
    TEST_ASSERT_LESS_OR_EQUAL(heard, fake.loudest);
    TEST_ASSERT_EQUAL(0, fake.volume_at_start[0]);
}

static void test_what_cannot_be_paused_stays_silent(void)
{
    fake_start(UTC, TUESDAY_0659);
    playing();
    fake.unpausable = true; // a computer's sound
    fake.power_off_setting = true;
    fake.volume = 80;
    TEST_ASSERT_EQUAL(ESP_OK, aka_clock_core_sleep_minutes(1));
    fake_run_ms(5 * MIN);
    TEST_ASSERT_EQUAL(0, fake.volume);
    TEST_ASSERT_EQUAL(0, fake.power_offs);
    fake.player.state = AKA_CLOCK_STOPPED;
    fake_run_ms(2 * SEC);
    TEST_ASSERT_EQUAL(80, fake.volume);
}

static void test_headphones_that_go_in_during_a_snooze(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake.plug = 0;
    fake_alarm(0, "07:00", "daily", TRACK, 80);
    fake_run_ms(2 * MIN);
    fake_key(AKA_KEY_ENC, AKA_KEY_PUSH);
    fake_run_ms(MIN);
    fake.plug = 1;
    fake_run_ms(10 * MIN);
    TEST_ASSERT_EQUAL(AKA_CLOCK_RING_ON, ring());
    TEST_ASSERT_EQUAL(30, fake.volume);
}

static void test_a_pulled_plug_does_not_silence_the_alarm(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_alarm(0, "07:00", "daily", TRACK, 80);
    fake_run_ms(2 * MIN + 30 * SEC);
    fake.plug = 0;
    fake.player.state = AKA_CLOCK_PAUSED; // the headphone rules
    fake_run_ms(5 * SEC);
    TEST_ASSERT_EQUAL(1, fake.starts);
    fake_run_ms(MIN);
    TEST_ASSERT_EQUAL(2, fake.starts);
    TEST_ASSERT_EQUAL(30, fake.volume_at_start[1]);
    fake.plug = 1;
    fake_run_ms(MIN);
    TEST_ASSERT_EQUAL(30, fake.volume);
}

static void test_a_plug_pulled_for_a_moment(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_alarm(0, "07:00", "daily", TRACK, 80);
    fake_run_ms(2 * MIN + 30 * SEC);
    fake.player.state = AKA_CLOCK_PAUSED; // over before the clock looked
    fake_run_ms(20 * SEC);
    TEST_ASSERT_EQUAL(2, fake.starts);
    TEST_ASSERT_EQUAL(30, fake.volume_at_start[1]);
}

static void test_a_station_held_by_the_headphone_rules(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake_alarm(0, "07:00", "daily", "radio:News", 30);
    fake_run_ms(2 * MIN);
    fake.plug = 0;
    fake.held = true;
    fake_run_ms(SEC);
    fake.plug = 1;
    fake_run_ms(12 * SEC);
    TEST_ASSERT_EQUAL(2, fake.starts);
    TEST_ASSERT_EQUAL_STRING("radio:News", fake.started[1]);
}

static void test_radio_mode_is_left_at_the_end_only(void)
{
    fake_start(UTC, TUESDAY_0659);
    fake.silent = "radio:";
    fake_alarm(0, "07:00", "daily", "radio:News", 30);
    fake_run_ms(MIN + 45 * SEC);
    TEST_ASSERT_EQUAL(0, fake.leaves);
    fake_key(AKA_KEY_ENC, AKA_KEY_PUSH);
    TEST_ASSERT_EQUAL(AKA_CLOCK_RING_SNOOZED, ring());
}

// ---------------- daylight saving (E-8) ----------------

static void across(const char *before, const char *first, const char *second)
{
    fake_start(CET, before);
    fake_alarm(0, "07:00", "daily", TRACK, 30);
    TEST_ASSERT_EQUAL(fake_at(first), aka_clock_core_status().next_alarm);
    fake_run_ms(2 * MIN);
    TEST_ASSERT_EQUAL(1, fake.starts);
    fake_key(AKA_KEY_ENC, AKA_KEY_LONG);
    TEST_ASSERT_EQUAL(fake_at(second), aka_clock_core_status().next_alarm);
}

static void test_local_seven_across_the_spring_change(void)
{
    across("2026-03-28 06:59:00", "2026-03-28 07:00:00", "2026-03-29 07:00:00");
    TEST_ASSERT_EQUAL(23 * 3600, fake_at("2026-03-29 07:00:00") - fake_at("2026-03-28 07:00:00"));
}

static void test_local_seven_across_the_autumn_change(void)
{
    across("2026-10-24 06:59:00", "2026-10-24 07:00:00", "2026-10-25 07:00:00");
    TEST_ASSERT_EQUAL(25 * 3600, fake_at("2026-10-25 07:00:00") - fake_at("2026-10-24 07:00:00"));
}

static void test_a_skipped_time_fires_once(void)
{
    fake_start(CET, "2026-03-29 01:00:00");
    fake_alarm(0, "02:30", "daily", TRACK, 30);
    const time_t next = aka_clock_core_status().next_alarm;
    TEST_ASSERT_GREATER_THAN(fake_at("2026-03-29 01:00:00"), next);
    TEST_ASSERT_LESS_THAN(fake_at("2026-03-29 05:00:00"), next);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_fade_levels);
    RUN_TEST(test_stops_at_line);
    RUN_TEST(test_minutes_range);
    RUN_TEST(test_volume_change_ends_the_timer);
    RUN_TEST(test_end_of_track);
    RUN_TEST(test_next_track_seen_before_its_event);
    RUN_TEST(test_a_skip_is_not_the_end);
    RUN_TEST(test_end_of_track_needs_an_end);
    RUN_TEST(test_power_off_after);
    RUN_TEST(test_no_power_off_with_an_alarm_set);
    RUN_TEST(test_fires_once_on_its_day);
    RUN_TEST(test_not_on_another_day);
    RUN_TEST(test_starts_at_zero_and_fades_in);
    RUN_TEST(test_snooze_fires_again);
    RUN_TEST(test_turn_and_push_snooze);
    RUN_TEST(test_stop_cancels);
    RUN_TEST(test_stops_after_60_minutes);
    RUN_TEST(test_60_minutes_also_end_a_snooze);
    RUN_TEST(test_two_at_the_same_minute);
    RUN_TEST(test_off_alarm_is_quiet);
    RUN_TEST(test_missing_file_falls_back_to_last_then_tone);
    RUN_TEST(test_radio_without_sound_falls_back_after_30_s);
    RUN_TEST(test_a_source_that_ends_starts_again);
    RUN_TEST(test_waits_for_the_mode);
    RUN_TEST(test_a_lowered_volume_stays);
    RUN_TEST(test_headphones_that_go_in_get_the_safe_level);
    RUN_TEST(test_a_dac_that_settles_is_no_new_plug);
    RUN_TEST(test_fetches_the_time_once_a_day);
    RUN_TEST(test_without_a_clock_nothing_fires);
    RUN_TEST(test_a_clock_set_past_the_time_does_not_ring_late);
    RUN_TEST(test_an_alarm_during_a_sleep_fade_is_not_louder_first);
    RUN_TEST(test_what_cannot_be_paused_stays_silent);
    RUN_TEST(test_headphones_that_go_in_during_a_snooze);
    RUN_TEST(test_a_pulled_plug_does_not_silence_the_alarm);
    RUN_TEST(test_a_plug_pulled_for_a_moment);
    RUN_TEST(test_a_station_held_by_the_headphone_rules);
    RUN_TEST(test_radio_mode_is_left_at_the_end_only);
    RUN_TEST(test_local_seven_across_the_spring_change);
    RUN_TEST(test_local_seven_across_the_autumn_change);
    RUN_TEST(test_a_skipped_time_fires_once);
    return UNITY_END();
}
