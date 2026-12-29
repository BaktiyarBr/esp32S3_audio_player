// The extra screens on the real UI core: splash, progress and errors, battery
// and charging, the lock notice, the source picker, the meters and the console.
#include <string.h>

#include "aka_bands.h"
#include "aka_console_priv.h"
#include "aka_look.h"
#include "fake_extra.h"
#include "fake_port.h"
#include "host_log.h"
#include "unity.h"

#define TICK_MS 100
#define ALLOWED 40 // pixels that may differ from a mock-up picture

static const char *const LOOKS[] = {[AKA_LOOK_CASSETTE] = "tape", [AKA_LOOK_LOUD] = "type"};

static bool logged(const char *text)
{
    return strstr(aka_host_log_text(), text) != NULL;
}

static const char *top(void)
{
    return fake_ui.ui.stack[fake_ui.ui.depth - 1]->name;
}

// Time passes; the animation task asks for a picture as on the board.
static void run(uint32_t ms)
{
    fake_ui_pump();
    for (uint32_t passed = 0; passed < ms; passed += TICK_MS) {
        fake_ui_advance(TICK_MS);
        if (aka_extra_tick_period_ms() != 0) {
            aka_ui_redraw();
            fake_ui_pump();
        }
    }
}

static void event(aka_event_id_t id, const void *data)
{
    aka_extra_event(id, data);
    fake_ui_pump();
}

static void inject(const char *name)
{
    TEST_ASSERT_TRUE(aka_extra_inject(name));
    fake_ui_pump();
}

static void show(const char *name)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show(name));
    fake_ui_pump();
}

static void console(const char *line)
{
    aka_console_execute(line);
    fake_ui_pump();
}

static void locked_press(aka_key_id_t key, aka_key_action_t action)
{
    const aka_event_key_t press = {.key = key, .action = action};
    event(AKA_EVENT_LOCKED_KEY, &press);
}

static void set_lock(bool locked)
{
    const aka_event_lock_t payload = {.locked = locked};
    event(AKA_EVENT_LOCK_CHANGED, &payload);
}

static void short_press(aka_key_id_t key)
{
    fake_ui_key(key, AKA_KEY_PRESS, 0);
    fake_ui_key(key, AKA_KEY_RELEASE, 0);
}

static void push_knob(void)
{
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
}

void setUp(void)
{
    fake_extra_reset();
    aka_look_set(AKA_LOOK_CASSETTE);
    aka_look_motion_set(AKA_MOTION_AUTO);
    aka_ui_backlight_set(true);
    aka_extra_state_reset();
    fake_ui_start();
    // The status icons live on between tests.
    aka_ui_status_set(AKA_ICON_LOCK, false);
    fake_ui_pump();
    aka_host_log_reset();
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL(0, fake_extra.locks);
}

static void splash_stays_a_second_then_gives_way_to_the_first_screen(void)
{
    aka_extra_splash_start();
    fake_ui_pump();
    TEST_ASSERT_EQUAL_STRING("splash", top());
    TEST_ASSERT_TRUE(logged("splash shown"));

    run(1000);
    TEST_ASSERT_EQUAL_STRING("splash", top());
    run(300);
    TEST_ASSERT_EQUAL_STRING("home", top());
    TEST_ASSERT_EQUAL(1, fake_ui.ui.depth);
}

static void splash_ignores_keys(void)
{
    aka_extra_splash_start();
    fake_ui_pump();

    short_press(AKA_KEY_MX4);

    TEST_ASSERT_EQUAL_STRING("splash", top());
    TEST_ASSERT_EQUAL(1, fake_ui.ui.depth);
}

static void splash_stays_over_a_screen_that_replaces_it(void)
{
    aka_extra_splash_start();
    fake_ui_pump();

    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_replace("demo"));
    run(500);
    TEST_ASSERT_EQUAL_STRING("splash", top());
    run(800);
    TEST_ASSERT_EQUAL_STRING("demo", top());
    TEST_ASSERT_EQUAL(1, fake_ui.ui.depth);
}

static void splash_uncovers_a_screen_shown_over_it(void)
{
    aka_extra_splash_start();
    fake_ui_pump();

    show("sources");
    TEST_ASSERT_EQUAL_STRING("splash", top());
    run(1300);
    TEST_ASSERT_EQUAL_STRING("sources", top());

    // The splash left underneath goes too.
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_pop());
    run(800);
    TEST_ASSERT_EQUAL_STRING("home", top());
    TEST_ASSERT_EQUAL(1, fake_ui.ui.depth);
}

static void typed_ui_command_ends_the_splash(void)
{
    aka_extra_splash_start();
    fake_ui_pump();

    console("ui show sources");
    TEST_ASSERT_EQUAL_STRING("sources", top());
    run(1500);
    TEST_ASSERT_EQUAL_STRING("sources", top());
    TEST_ASSERT_EQUAL(2, fake_ui.ui.depth);
}

static void typed_progress_is_not_hidden_by_the_splash(void)
{
    aka_extra_splash_start();
    fake_ui_pump();

    console("ui progress 40 Updating");

    TEST_ASSERT_EQUAL_STRING("progress", top());
    TEST_ASSERT_EQUAL(2, fake_ui.ui.depth);
}

// An error is up; a retry fails again before the UI has drawn anything.
static void stale_progress_does_not_take_a_queued_error_with_it(void)
{
    console("ui progress 40 Updating");
    console("ui error E03");

    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_progress(10, "Again"));
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_error("E03"));
    fake_ui_pump();
    run(300);

    TEST_ASSERT_EQUAL_STRING("error", top());
    push_knob();
    run(300);
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void reports_after_a_closed_warning_open_one_progress_screen(void)
{
    inject("batt_critical");
    push_knob();

    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_progress(10, "a"));
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_progress(20, "b"));
    fake_ui_pump();

    TEST_ASSERT_EQUAL_STRING("progress", top());
    TEST_ASSERT_EQUAL(2, fake_ui.ui.depth);
}

static void charging_screen_does_not_cover_an_update_or_an_error(void)
{
    console("ui progress 40 Updating");
    inject("charging");
    TEST_ASSERT_EQUAL_STRING("progress", top());

    console("ui error E03");
    inject("discharging");
    inject("charging");
    TEST_ASSERT_EQUAL_STRING("error", top());

    push_knob();
    run(300);
    event(AKA_EVENT_PLAY_STOPPED, NULL);
    TEST_ASSERT_EQUAL_STRING("charging", top());
}

// The warning covers the update and the error when the charger comes; its
// close is still queued when the charging screen would open.
static void charger_does_not_cover_an_update_under_the_battery_warning(void)
{
    console("ui progress 40 Updating");
    inject("batt_critical");

    const aka_event_charge_t charge = {.state = AKA_CHARGE_CHARGING};
    event(AKA_EVENT_CHARGE_CHANGED, &charge);

    TEST_ASSERT_EQUAL_STRING("progress", top());
}

static void charger_does_not_cover_an_error_under_the_lock_notice(void)
{
    console("ui error E03");
    set_lock(true);
    locked_press(AKA_KEY_MX1, AKA_KEY_PRESS);

    const aka_event_charge_t charge = {.state = AKA_CHARGE_CHARGING};
    event(AKA_EVENT_CHARGE_CHANGED, &charge);
    run(1500);

    TEST_ASSERT_EQUAL_STRING("error", top());
}

// An update retried over its error, then left with "back": nothing blocks.
static void charging_screen_opens_after_a_retried_update_is_left(void)
{
    console("ui progress 40 Updating");
    console("ui error E03");
    console("ui progress 10 Again");
    run(300);
    short_press(AKA_KEY_MX4);
    fake_ui_pump();

    inject("charging");

    TEST_ASSERT_EQUAL_STRING("charging", top());
}

static void progress_outside_0_to_100_is_refused(void)
{
    console("ui progress 101 x");
    console("ui progress -1 x");
    console("ui progress four x");
    console("ui progress 40");

    TEST_ASSERT_EQUAL_STRING("home", top());
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_ui_progress(1, NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_ui_error(NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_ui_error(""));
}

static void closing_an_error_leaves_no_progress_screen_behind(void)
{
    console("ui progress 40 Updating");
    console("ui error E03");

    TEST_ASSERT_EQUAL_STRING("error", top());

    push_knob();
    run(300);
    TEST_ASSERT_EQUAL_STRING("home", top());
    TEST_ASSERT_EQUAL(1, fake_ui.ui.depth);
}

// The same when something else covered the progress screen at the time.
static void covered_progress_screen_does_not_come_back_after_an_error(void)
{
    console("ui progress 40 Updating");
    set_lock(true);
    locked_press(AKA_KEY_MX1, AKA_KEY_PRESS);

    console("ui error E03");
    run(1500);
    push_knob();
    run(300);

    TEST_ASSERT_EQUAL_STRING("home", top());
    TEST_ASSERT_EQUAL(1, fake_ui.ui.depth);
}

// The card goes during an update while redraws are still queued: the UI draws
// the progress screen once more before it opens the error.
static void error_survives_redraws_queued_before_it(void)
{
    console("ui progress 40 Updating");

    aka_ui_redraw();
    aka_extra_event(AKA_EVENT_SD_REMOVED, NULL);
    fake_ui_pump();

    TEST_ASSERT_EQUAL_STRING("error", top());
    push_knob();
    run(300);
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void report_right_after_an_error_is_shown(void)
{
    console("ui progress 40 Updating");

    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_error("E03"));
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_progress(10, "Again"));
    fake_ui_pump();
    run(300);

    TEST_ASSERT_EQUAL_STRING("progress", top());
}

static void progress_reports_do_not_close_a_covered_battery_warning(void)
{
    console("ui progress 40 Updating");
    inject("batt_critical");
    show("sources");

    console("ui progress 50 Updating");
    TEST_ASSERT_EQUAL_STRING("progress", top());

    short_press(AKA_KEY_MX4);
    short_press(AKA_KEY_MX4);
    TEST_ASSERT_EQUAL_STRING("battery", top());
}

static void progress_reports_leave_the_battery_warning_up(void)
{
    char half[FAKE_DUMP_BYTES];
    char after[FAKE_DUMP_BYTES];
    console("ui progress 50 Updating");
    fake_ui_dump(half);
    console("ui progress 40 Updating");
    inject("batt_critical");

    console("ui progress 50 Updating");
    TEST_ASSERT_EQUAL_STRING("battery", top());

    push_knob();
    TEST_ASSERT_EQUAL_STRING("progress", top());
    fake_ui_dump(after);
    TEST_ASSERT_EQUAL_STRING(half, after);
}

static void known_and_unknown_codes_differ_on_screen(void)
{
    char first[FAKE_DUMP_BYTES];
    char other[FAKE_DUMP_BYTES];
    console("ui error E01");
    TEST_ASSERT_EQUAL_STRING("error", top());
    fake_ui_dump(first);

    console("ui error E99");
    fake_ui_dump(other);
    TEST_ASSERT_TRUE(strcmp(first, other) != 0);
    TEST_ASSERT_EQUAL(2, fake_ui.ui.depth); // one error screen, not two

    short_press(AKA_KEY_MX4);
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void missing_card_opens_e01_and_its_return_closes_it(void)
{
    inject("sd_removed");
    TEST_ASSERT_EQUAL_STRING("error", top());
    TEST_ASSERT_TRUE(logged("error E01"));

    inject("sd_mounted");
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void card_error_counts_only_without_a_mounted_card(void)
{
    event(AKA_EVENT_SD_ERROR, NULL);
    TEST_ASSERT_EQUAL_STRING("home", top());

    fake_extra.sd_mounted = false;
    event(AKA_EVENT_SD_ERROR, NULL);
    TEST_ASSERT_EQUAL_STRING("error", top());
}

static void stopped_dac_clock_opens_e02_and_underruns_do_not(void)
{
    const aka_event_audio_fault_t late = {.reason = AKA_AUDIO_FAULT_UNDERRUNS};
    event(AKA_EVENT_AUDIO_FAULT, &late);
    TEST_ASSERT_EQUAL_STRING("home", top());

    inject("dac_fault");
    TEST_ASSERT_EQUAL_STRING("error", top());
    TEST_ASSERT_TRUE(logged("error E02"));

    // A card coming back is not the cure for it.
    inject("sd_mounted");
    TEST_ASSERT_EQUAL_STRING("error", top());
}

static void low_battery_is_a_toast(void)
{
    inject("batt_low");

    TEST_ASSERT_TRUE(logged("toast LOW BATTERY"));
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void critical_battery_is_a_full_screen_until_charging_starts(void)
{
    fake_extra.idle = false;
    inject("batt_critical");
    TEST_ASSERT_EQUAL_STRING("battery", top());
    TEST_ASSERT_GREATER_THAN_INT(150, fake_ui_pixels(0, 9, 84, 48));

    inject("charging");
    TEST_ASSERT_EQUAL_STRING("home", top());
}

// On the board aka_ui asks for a redraw on CHARGE_CHANGED before this component
// hears of it, and the event task outruns the UI task: nothing is drawn between.
static void charger_turns_the_critical_warning_into_the_charging_screen(void)
{
    inject("batt_critical");
    const aka_event_charge_t charging = {.state = AKA_CHARGE_CHARGING};

    aka_ui_redraw();
    event(AKA_EVENT_CHARGE_CHANGED, &charging);
    run(300);

    TEST_ASSERT_EQUAL_STRING("charging", top());
    TEST_ASSERT_EQUAL(2, fake_ui.ui.depth);
}

static void queued_redraws_close_one_screen_only(void)
{
    show("demo");
    inject("sd_removed");
    TEST_ASSERT_EQUAL(3, fake_ui.ui.depth);

    aka_ui_redraw();
    aka_ui_redraw();
    event(AKA_EVENT_SD_MOUNTED, NULL);

    TEST_ASSERT_EQUAL_STRING("demo", top());
}

static void splash_drawn_twice_before_it_goes_uncovers_only_once(void)
{
    aka_extra_splash_start();
    fake_ui_pump();
    show("demo");
    show("sources");
    fake_ui.now_ms += AKA_EXTRA_SPLASH_MS;

    // Two messages wait: the splash is drawn after each.
    aka_ui_redraw();
    aka_ui_redraw();
    fake_ui_pump();

    TEST_ASSERT_EQUAL_STRING("sources", top());
}

static void critical_warning_closes_on_select(void)
{
    inject("batt_critical");
    push_knob();

    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void charging_screen_stays_until_the_charger_goes(void)
{
    inject("charging");
    TEST_ASSERT_EQUAL_STRING("charging", top());
    run(2500);
    TEST_ASSERT_EQUAL_STRING("charging", top());

    inject("discharging");
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void charging_says_how_long_it_takes_if_that_is_known(void)
{
    char unknown_time[FAKE_DUMP_BYTES];
    char known_time[FAKE_DUMP_BYTES];
    char unknown_charge[FAKE_DUMP_BYTES];
    inject("charging");
    fake_ui_dump(unknown_time);

    fake_extra.minutes_to_full = 50;
    aka_ui_redraw();
    fake_ui_pump();
    fake_ui_dump(known_time);
    TEST_ASSERT_TRUE(strcmp(unknown_time, known_time) != 0);

    fake_extra.battery_percent = -1;
    aka_ui_redraw();
    fake_ui_pump();
    fake_ui_dump(unknown_charge);
    TEST_ASSERT_TRUE(strcmp(known_time, unknown_charge) != 0);
    TEST_ASSERT_EQUAL_STRING("charging", top());
}

static void key_closes_the_charging_screen_until_the_next_time(void)
{
    inject("charging");
    short_press(AKA_KEY_MX4);
    TEST_ASSERT_EQUAL_STRING("home", top());
    TEST_ASSERT_EQUAL(1, fake_ui.ui.depth); // MX4 did not open the menu as well

    inject("charging"); // no news
    TEST_ASSERT_EQUAL_STRING("home", top());

    inject("discharging");
    inject("charging");
    TEST_ASSERT_EQUAL_STRING("charging", top());
}

static void lock_gesture_leaves_the_charging_screen_up(void)
{
    inject("charging");

    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_LONG, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);

    TEST_ASSERT_EQUAL_STRING("charging", top());
}

static void charging_screen_waits_until_nothing_plays(void)
{
    fake_extra.idle = false;
    inject("charging");
    TEST_ASSERT_EQUAL_STRING("home", top());

    fake_extra.idle = true;
    event(AKA_EVENT_PLAY_STOPPED, NULL);
    TEST_ASSERT_EQUAL_STRING("charging", top());

    fake_extra.idle = false;
    event(AKA_EVENT_PLAY_STARTED, NULL);
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void refused_key_shows_locked_for_about_a_second(void)
{
    show("demo");
    set_lock(true);

    locked_press(AKA_KEY_MX1, AKA_KEY_PRESS);
    TEST_ASSERT_EQUAL_STRING("locked", top());
    fake_ui_assert_close("look/tape_toast.txt", ALLOWED);

    run(1000);
    TEST_ASSERT_EQUAL_STRING("locked", top());
    run(300);
    TEST_ASSERT_EQUAL_STRING("demo", top());
}

static void release_alone_shows_no_notice(void)
{
    set_lock(true);

    locked_press(AKA_KEY_MX1, AKA_KEY_RELEASE);

    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void unlocking_ends_the_notice_and_the_lock_icon_follows(void)
{
    char unlocked[FAKE_DUMP_BYTES];
    char locked[FAKE_DUMP_BYTES];
    fake_ui_dump(unlocked);

    set_lock(true);
    fake_ui_dump(locked);
    TEST_ASSERT_TRUE(strcmp(unlocked, locked) != 0); // the status bar

    locked_press(AKA_KEY_MX4, AKA_KEY_PRESS);
    TEST_ASSERT_EQUAL_STRING("locked", top());
    set_lock(false);
    TEST_ASSERT_EQUAL_STRING("home", top());
    fake_ui_dump(locked);
    TEST_ASSERT_EQUAL_STRING(unlocked, locked);
}

// A key as on the board: the screens get it, and so does the event handler.
static void board_key(aka_key_id_t key, aka_key_action_t action)
{
    const aka_event_key_t press = {.key = key, .action = action};
    fake_ui_key(key, action, 0);
    event(AKA_EVENT_KEY, &press);
}

static void holding_mx1_opens_the_source_picker(void)
{
    board_key(AKA_KEY_MX1, AKA_KEY_PRESS);
    TEST_ASSERT_EQUAL_STRING("home", top());

    board_key(AKA_KEY_MX1, AKA_KEY_LONG);

    TEST_ASSERT_EQUAL_STRING("sources", top()); // while still held
}

static void a_short_press_of_mx1_does_not_open_the_source_picker(void)
{
    board_key(AKA_KEY_MX1, AKA_KEY_PRESS);
    board_key(AKA_KEY_MX1, AKA_KEY_RELEASE);

    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void holding_mx1_twice_opens_the_source_picker_once(void)
{
    for (int hold = 0; hold < 2; hold++) {
        board_key(AKA_KEY_MX1, AKA_KEY_PRESS);
        board_key(AKA_KEY_MX1, AKA_KEY_LONG);
        board_key(AKA_KEY_MX1, AKA_KEY_RELEASE);
        TEST_ASSERT_EQUAL_STRING("sources", top());
    }

    board_key(AKA_KEY_MX4, AKA_KEY_PRESS);
    board_key(AKA_KEY_MX4, AKA_KEY_RELEASE);

    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void built_source_is_selected_and_posted(void)
{
    console("ui show sources");

    push_knob();

    TEST_ASSERT_EQUAL_STRING("local", fake_extra.posted);
    TEST_ASSERT_EQUAL(1, fake_extra.posts);
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void source_that_is_not_built_cannot_be_selected(void)
{
    show("sources");
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, 1);
    push_knob();
    TEST_ASSERT_EQUAL(0, fake_extra.posts);
    TEST_ASSERT_TRUE(logged("toast Not built in"));

    fake_extra.sources = 1u << AKA_EXTRA_SOURCE_LOCAL | 1u << AKA_EXTRA_SOURCE_AIRPLAY;
    fake_ui_advance(AKA_UI_TOAST_MS + 100);
    push_knob();
    TEST_ASSERT_EQUAL_STRING("airplay", fake_extra.posted);
    show("sources");
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, -5);
}

// Turns to a row of the source picker, counted from the top, and pushes it.
static void select_source_row(int row)
{
    show("sources");
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, -10);
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, row);
    push_knob();
}

// Under Local SD, AirPlay and USB; the knob stops at the last row.
static void every_network_client_has_a_row_of_its_own(void)
{
    fake_extra.sources = ~0u;

    select_source_row(3);
    TEST_ASSERT_EQUAL_STRING("netclient:lyrion", fake_extra.posted);
    select_source_row(4);
    TEST_ASSERT_EQUAL_STRING("netclient:snapcast", fake_extra.posted);
    select_source_row(5);
    TEST_ASSERT_EQUAL_STRING("netclient:spotify", fake_extra.posted);
    select_source_row(10);
    TEST_ASSERT_EQUAL_STRING("netclient:spotify", fake_extra.posted);
}

static void client_that_is_not_built_cannot_be_selected(void)
{
    fake_extra.sources = 1u << AKA_EXTRA_SOURCE_LOCAL | 1u << AKA_EXTRA_SOURCE_SNAPCAST;

    select_source_row(AKA_EXTRA_SOURCE_LYRION);
    TEST_ASSERT_EQUAL(0, fake_extra.posts);
    TEST_ASSERT_TRUE(logged("toast Not built in"));

    fake_ui_advance(AKA_UI_TOAST_MS + 100);
    select_source_row(AKA_EXTRA_SOURCE_SNAPCAST);
    TEST_ASSERT_EQUAL_STRING("netclient:snapcast", fake_extra.posted);
}

static void source_list_follows_the_knob(void)
{
    char first[FAKE_DUMP_BYTES];
    char last[FAKE_DUMP_BYTES];
    fake_extra.sources = ~0u;
    show("sources");
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, -10);
    fake_ui_advance(1000); // the rows have slid into place
    fake_ui_dump(first);

    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, 10);
    fake_ui_advance(1000);
    fake_ui_dump(last);

    TEST_ASSERT_TRUE(strcmp(first, last) != 0);
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, -10);
}

static void meters_listen_only_while_they_are_seen(void)
{
    char needles[FAKE_DUMP_BYTES];
    char bars[FAKE_DUMP_BYTES];
    console("ui show spectrum");
    TEST_ASSERT_EQUAL(1, fake_extra.listening);
    TEST_ASSERT_EQUAL_UINT32(AKA_EXTRA_METER_PERIOD_MS, aka_extra_tick_period_ms());
    fake_ui_dump(needles);

    push_knob(); // the other picture of the same screen
    TEST_ASSERT_EQUAL_STRING("spectrum", top());
    TEST_ASSERT_EQUAL(1, fake_extra.listening);
    fake_ui_dump(bars);
    TEST_ASSERT_TRUE(strcmp(needles, bars) != 0);
    push_knob();
    fake_ui_dump(bars);
    TEST_ASSERT_EQUAL_STRING(needles, bars);

    short_press(AKA_KEY_MX4);
    TEST_ASSERT_EQUAL(0, fake_extra.listening);
    TEST_ASSERT_EQUAL_UINT32(0, aka_extra_tick_period_ms());
}

// The meter has a picture to draw even where pictures may not move.
static void meter_is_drawn_again_in_the_dark(void)
{
    aka_ui_backlight_set(false);
    show("spectrum");

    TEST_ASSERT_TRUE(aka_extra_tick_draws());
}

static void band_levels_listen_only_when_asked(void)
{
    uint8_t levels[AKA_BANDS_COUNT];
    fake_extra.levels.bars[0] = AKA_EXTRA_SPECTRUM_PIXELS;
    fake_extra.levels.bars[11] = AKA_EXTRA_SPECTRUM_PIXELS / 2;
    aka_bands_levels(levels);
    TEST_ASSERT_EQUAL(0, levels[0]);

    aka_bands_listen(true);
    aka_bands_listen(true);
    TEST_ASSERT_EQUAL(1, fake_extra.listening);
    TEST_ASSERT_FALSE(aka_extra_tick_draws()); // who asked draws itself
    aka_bands_levels(levels);
    TEST_ASSERT_EQUAL(AKA_BANDS_FULL, levels[0]);
    TEST_ASSERT_EQUAL(AKA_BANDS_FULL / 2, levels[11]);

    // The meter keeps the analysis going when the letters stop asking.
    show("spectrum");
    aka_bands_listen(false);
    TEST_ASSERT_EQUAL(1, fake_extra.listening);
    short_press(AKA_KEY_MX4);
    TEST_ASSERT_EQUAL(0, fake_extra.listening);
}

// Loud type's bars: 6 pixels for a band, 7 apart, and a peak of 2 rows.
static void spectrum_draws_a_bar_and_its_peak_per_band(void)
{
    aka_look_set(AKA_LOOK_LOUD);
    fake_extra.levels.bars[6] = 30;
    fake_extra.levels.peaks[6] = 34;

    show("spectrum");

    TEST_ASSERT_EQUAL_INT(6 * 30 + 6 * 2, fake_ui_pixels(6 * 7, 0, 7 * 7, 48));
    TEST_ASSERT_EQUAL_INT(6 * 6 * 2, fake_ui_pixels(0, 0, 6 * 7, 48));
}

static void meter_as_the_mock_up(void)
{
    static const struct {
        uint8_t level;
        const char *picture;
    } CASES[] = {{0, "0"}, {AKA_EXTRA_VU_PIXELS / 2, "5"}, {AKA_EXTRA_VU_PIXELS, "1"}};
    char name[64];
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        fake_extra.levels.vu[0] = CASES[i].level;
        fake_extra.levels.vu[1] = CASES[i].level;
        show("vu");
        snprintf(name, sizeof(name), "extra/meter_%s.txt", CASES[i].picture);
        fake_ui_assert_close(name, ALLOWED);
        console("ui back");
    }
}

static void bars_as_the_mock_up(void)
{
    static const struct {
        uint8_t level;
        const char *picture;
    } CASES[] = {{0, "0"}, {AKA_EXTRA_SPECTRUM_PIXELS / 2, "5"}, {AKA_EXTRA_SPECTRUM_PIXELS, "1"}};
    char name[64];
    aka_look_set(AKA_LOOK_LOUD);
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        for (int band = 0; band < AKA_EXTRA_BANDS; band++) {
            fake_extra.levels.bars[band] = CASES[i].level;
            fake_extra.levels.peaks[band] = CASES[i].level;
        }
        show("spectrum");
        snprintf(name, sizeof(name), "extra/bars_%s.txt", CASES[i].picture);
        fake_ui_assert_close(name, ALLOWED);
        console("ui back");
    }
}

// Splash, charging, update progress, E01, the battery warning and the sources.
static void system_pictures_as_the_mock_up(void)
{
    static const char *const EVENTS[][2] = {{"charging", "charging"}, {"batt_critical", "low"}};
    char name[64];
    for (int look = 0; look <= AKA_LOOK_LOUD; look++) {
        for (size_t i = 0; i < sizeof(EVENTS) / sizeof(EVENTS[0]); i++) {
            setUp();
            aka_look_set((aka_look_t)look);
            fake_extra.battery_percent = i == 0 ? 62 : 3;
            fake_extra.minutes_to_full = 50;
            fake_extra.idle = i == 0;
            inject(EVENTS[i][0]);
            snprintf(name, sizeof(name), "extra/%s_%s.txt", LOOKS[look], EVENTS[i][1]);
            fake_ui_assert_close(name, ALLOWED);
        }

        setUp();
        aka_look_set((aka_look_t)look);
        aka_extra_splash_start();
        fake_ui_pump();
        snprintf(name, sizeof(name), "extra/%s_splash.txt", LOOKS[look]);
        fake_ui_assert_close(name, ALLOWED);

        setUp();
        aka_look_set((aka_look_t)look);
        console("ui progress 0 Updating");
        snprintf(name, sizeof(name), "extra/%s_update.txt", LOOKS[look]);
        fake_ui_assert_close(name, ALLOWED);

        setUp();
        aka_look_set((aka_look_t)look);
        console("ui error E01");
        snprintf(name, sizeof(name), "look/%s_nocard.txt", LOOKS[look]);
        fake_ui_assert_close(name, ALLOWED);

        setUp();
        aka_look_set((aka_look_t)look);
        fake_extra.sources = ~0u & ~(1u << AKA_EXTRA_SOURCE_SPOTIFY);
        fake_extra.mode = "airplay";
        show("sources");
        fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, -10);
        fake_ui_advance(1000);
        snprintf(name, sizeof(name), "extra/%s_sources.txt", LOOKS[look]);
        fake_ui_assert_close(name, ALLOWED);
        // To the pixel: "N/A" differs from "On" by less than other pictures may.
        fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, 10);
        fake_ui_advance(1000);
        snprintf(name, sizeof(name), "extra/%s_sources_na.txt", LOOKS[look]);
        fake_ui_assert_close(name, 0);
        fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, -10);
    }
}

// Charging and the update are a tape that turns in Cassette.
static void tape_turns_only_if_pictures_may(void)
{
    static const char *const WHAT[] = {"ui progress 40 Updating", "ui event charging"};
    for (size_t i = 0; i < sizeof(WHAT) / sizeof(WHAT[0]); i++) {
        for (int still = 0; still < 2; still++) {
            setUp();
            aka_look_motion_set(still ? AKA_MOTION_OFF : AKA_MOTION_ON);
            char first[FAKE_DUMP_BYTES];
            char later[FAKE_DUMP_BYTES];
            console(WHAT[i]);
            fake_ui_dump(first);
            fake_ui_advance(600);
            fake_ui_dump(later);
            TEST_ASSERT_EQUAL(!still, strcmp(first, later) != 0);
        }
    }
}

// A lock notice or another screen on top does not undo what the knob chose;
// going back does.
static void meter_keeps_the_picture_the_knob_chose(void)
{
    char own[FAKE_DUMP_BYTES];
    char chosen[FAKE_DUMP_BYTES];
    char after[FAKE_DUMP_BYTES];
    show("spectrum");
    fake_ui_dump(own);
    push_knob();
    fake_ui_dump(chosen);

    set_lock(true);
    locked_press(AKA_KEY_MX1, AKA_KEY_PRESS);
    TEST_ASSERT_EQUAL_STRING("locked", top());
    run(1500);
    set_lock(false);
    TEST_ASSERT_EQUAL_STRING("spectrum", top());
    fake_ui_dump(after);
    TEST_ASSERT_EQUAL_STRING_LEN(chosen + 9 * (AKA_LCD_WIDTH + 1), after + 9 * (AKA_LCD_WIDTH + 1),
                                 39 * (AKA_LCD_WIDTH + 1));

    short_press(AKA_KEY_MX4);
    show("spectrum");
    fake_ui_dump(after);
    TEST_ASSERT_EQUAL_STRING_LEN(own + 9 * (AKA_LCD_WIDTH + 1), after + 9 * (AKA_LCD_WIDTH + 1),
                                 39 * (AKA_LCD_WIDTH + 1));
    TEST_ASSERT_TRUE(strcmp(chosen + 9 * (AKA_LCD_WIDTH + 1), after + 9 * (AKA_LCD_WIDTH + 1))
                     != 0);
}

static void splash_moves_only_if_pictures_may(void)
{
    for (int look = 0; look <= AKA_LOOK_LOUD; look++) {
        for (int still = 0; still < 2; still++) {
            setUp();
            aka_look_set((aka_look_t)look);
            aka_look_motion_set(still ? AKA_MOTION_OFF : AKA_MOTION_ON);
            char first[FAKE_DUMP_BYTES];
            char later[FAKE_DUMP_BYTES];
            aka_extra_splash_start();
            fake_ui_pump();
            fake_ui_dump(first);
            fake_ui_advance(600);
            aka_ui_redraw();
            fake_ui_pump();
            fake_ui_dump(later);
            TEST_ASSERT_EQUAL(!still, strcmp(first, later) != 0);
        }
    }
}

static void console_hands_other_ui_commands_on(void)
{
    TEST_ASSERT_TRUE(aka_extra_console_chained());

    console("ui show demo");
    TEST_ASSERT_EQUAL_STRING("demo", top());
    console("ui back");
    TEST_ASSERT_EQUAL_STRING("home", top());
    console("ui toast hello");
    TEST_ASSERT_TRUE(logged("toast hello"));
    console("ui event batt_critical");
    TEST_ASSERT_EQUAL_STRING("battery", top());
    console("ui event nothing");
    TEST_ASSERT_EQUAL_STRING("battery", top());
    TEST_ASSERT_FALSE(aka_extra_inject("nothing"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(splash_stays_a_second_then_gives_way_to_the_first_screen);
    RUN_TEST(splash_ignores_keys);
    RUN_TEST(splash_stays_over_a_screen_that_replaces_it);
    RUN_TEST(splash_uncovers_a_screen_shown_over_it);
    RUN_TEST(typed_ui_command_ends_the_splash);
    RUN_TEST(typed_progress_is_not_hidden_by_the_splash);
    RUN_TEST(stale_progress_does_not_take_a_queued_error_with_it);
    RUN_TEST(reports_after_a_closed_warning_open_one_progress_screen);
    RUN_TEST(charging_screen_does_not_cover_an_update_or_an_error);
    RUN_TEST(charger_does_not_cover_an_update_under_the_battery_warning);
    RUN_TEST(charger_does_not_cover_an_error_under_the_lock_notice);
    RUN_TEST(charging_screen_opens_after_a_retried_update_is_left);
    RUN_TEST(progress_outside_0_to_100_is_refused);
    RUN_TEST(closing_an_error_leaves_no_progress_screen_behind);
    RUN_TEST(covered_progress_screen_does_not_come_back_after_an_error);
    RUN_TEST(progress_reports_leave_the_battery_warning_up);
    RUN_TEST(error_survives_redraws_queued_before_it);
    RUN_TEST(report_right_after_an_error_is_shown);
    RUN_TEST(progress_reports_do_not_close_a_covered_battery_warning);
    RUN_TEST(charger_turns_the_critical_warning_into_the_charging_screen);
    RUN_TEST(queued_redraws_close_one_screen_only);
    RUN_TEST(splash_drawn_twice_before_it_goes_uncovers_only_once);
    RUN_TEST(known_and_unknown_codes_differ_on_screen);
    RUN_TEST(missing_card_opens_e01_and_its_return_closes_it);
    RUN_TEST(card_error_counts_only_without_a_mounted_card);
    RUN_TEST(stopped_dac_clock_opens_e02_and_underruns_do_not);
    RUN_TEST(low_battery_is_a_toast);
    RUN_TEST(critical_battery_is_a_full_screen_until_charging_starts);
    RUN_TEST(critical_warning_closes_on_select);
    RUN_TEST(charging_screen_stays_until_the_charger_goes);
    RUN_TEST(charging_says_how_long_it_takes_if_that_is_known);
    RUN_TEST(key_closes_the_charging_screen_until_the_next_time);
    RUN_TEST(lock_gesture_leaves_the_charging_screen_up);
    RUN_TEST(charging_screen_waits_until_nothing_plays);
    RUN_TEST(refused_key_shows_locked_for_about_a_second);
    RUN_TEST(release_alone_shows_no_notice);
    RUN_TEST(unlocking_ends_the_notice_and_the_lock_icon_follows);
    RUN_TEST(holding_mx1_opens_the_source_picker);
    RUN_TEST(a_short_press_of_mx1_does_not_open_the_source_picker);
    RUN_TEST(holding_mx1_twice_opens_the_source_picker_once);
    RUN_TEST(built_source_is_selected_and_posted);
    RUN_TEST(source_that_is_not_built_cannot_be_selected);
    RUN_TEST(every_network_client_has_a_row_of_its_own);
    RUN_TEST(client_that_is_not_built_cannot_be_selected);
    RUN_TEST(source_list_follows_the_knob);
    RUN_TEST(meters_listen_only_while_they_are_seen);
    RUN_TEST(spectrum_draws_a_bar_and_its_peak_per_band);
    RUN_TEST(meter_is_drawn_again_in_the_dark);
    RUN_TEST(band_levels_listen_only_when_asked);
    RUN_TEST(meter_as_the_mock_up);
    RUN_TEST(bars_as_the_mock_up);
    RUN_TEST(system_pictures_as_the_mock_up);
    RUN_TEST(splash_moves_only_if_pictures_may);
    RUN_TEST(tape_turns_only_if_pictures_may);
    RUN_TEST(meter_keeps_the_picture_the_knob_chose);
    RUN_TEST(console_hands_other_ui_commands_on);
    return UNITY_END();
}
