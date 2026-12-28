// The power states, the CPU frequency and the PM lock table.
#include <stdio.h>
#include <string.h>

#include "aka_pm_ble.h"
#include "aka_pm_priv.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static aka_pm_conditions_t at(uint32_t now_ms, uint32_t timeout_s)
{
    return (aka_pm_conditions_t){
        .now_ms = now_ms, .busy_ms = 0, .backlight_timeout_s = timeout_s, .may_sleep = true};
}

static void test_idle_goes_dim_dark_display_off_then_sleep(void)
{
    aka_pm_machine_t machine = aka_pm_machine_init(0);
    aka_pm_view_t view = aka_pm_machine_step(machine, at(4999, 5));
    TEST_ASSERT_EQUAL(AKA_PM_ACTIVE, view.machine.state);
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_FULL, view.light);
    TEST_ASSERT_EQUAL(AKA_PM_DIM, view.next);
    TEST_ASSERT_EQUAL_UINT32(1, view.next_in_ms);

    view = aka_pm_machine_step(view.machine, at(5000, 5));
    TEST_ASSERT_EQUAL(AKA_PM_DIM, view.machine.state);
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_DIM, view.light);

    view = aka_pm_machine_step(view.machine, at(5000 + AKA_PM_DIM_MS, 5));
    TEST_ASSERT_EQUAL(AKA_PM_DIM, view.machine.state);
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_OFF, view.light);
    TEST_ASSERT_TRUE(view.display_on);

    view = aka_pm_machine_step(view.machine, at(60000, 5));
    TEST_ASSERT_EQUAL(AKA_PM_DISPLAY_OFF, view.machine.state);
    TEST_ASSERT_FALSE(view.display_on);
    TEST_ASSERT_TRUE(view.sleep_due);

    const aka_pm_machine_t asleep = aka_pm_machine_sleep(view.machine, view.machine.inputs);
    TEST_ASSERT_EQUAL(AKA_PM_IDLE_SLEEP, asleep.state);
    view = aka_pm_machine_step(asleep, at(70000, 5));
    TEST_ASSERT_EQUAL(AKA_PM_IDLE_SLEEP, view.machine.state);
    TEST_ASSERT_FALSE(view.sleep_due);
}

// E-7
static void test_a_key_during_the_transition_to_sleep_cancels_it(void)
{
    aka_pm_view_t view = aka_pm_machine_step(aka_pm_machine_init(0), at(60000, 10));
    TEST_ASSERT_EQUAL(AKA_PM_DISPLAY_OFF, view.machine.state);
    TEST_ASSERT_TRUE(view.sleep_due);
    const uint32_t inputs = view.machine.inputs; // the transition begins

    const aka_pm_machine_t pressed = aka_pm_machine_input(view.machine, 60010);
    const aka_pm_machine_t after = aka_pm_machine_sleep(pressed, inputs);
    TEST_ASSERT_EQUAL(AKA_PM_ACTIVE, after.state);

    view = aka_pm_machine_step(after, at(60020, 10));
    TEST_ASSERT_EQUAL(AKA_PM_ACTIVE, view.machine.state);
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_FULL, view.light);
    TEST_ASSERT_TRUE(view.display_on);
    TEST_ASSERT_FALSE(view.sleep_due);
}

static void test_playing_never_sleeps_but_the_screen_goes_dark(void)
{
    aka_pm_conditions_t playing = at(600000, 10);
    playing.busy_ms = 600000;
    playing.may_sleep = false;
    const aka_pm_view_t view = aka_pm_machine_step(aka_pm_machine_init(0), playing);
    TEST_ASSERT_EQUAL(AKA_PM_DISPLAY_OFF, view.machine.state);
    TEST_ASSERT_FALSE(view.sleep_due);
    TEST_ASSERT_EQUAL_UINT32(AKA_PM_NEVER, view.next_in_ms);
}

static void test_sleep_waits_for_a_pause_of_a_minute(void)
{
    aka_pm_conditions_t paused = at(100000, 10);
    paused.busy_ms = 70000; // paused 30 s ago, no input for 100 s
    aka_pm_view_t view = aka_pm_machine_step(aka_pm_machine_init(0), paused);
    TEST_ASSERT_FALSE(view.sleep_due);
    TEST_ASSERT_EQUAL(AKA_PM_IDLE_SLEEP, view.next);
    TEST_ASSERT_EQUAL_UINT32(30000, view.next_in_ms);
    paused.now_ms = 130000;
    view = aka_pm_machine_step(view.machine, paused);
    TEST_ASSERT_TRUE(view.sleep_due);
}

static void test_a_timeout_of_zero_keeps_light_and_display_on(void)
{
    const aka_pm_view_t view = aka_pm_machine_step(aka_pm_machine_init(0), at(900000, 0));
    TEST_ASSERT_EQUAL(AKA_PM_ACTIVE, view.machine.state);
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_FULL, view.light);
    TEST_ASSERT_TRUE(view.display_on);
    TEST_ASSERT_FALSE(view.sleep_due);
}

static void test_a_long_timeout_keeps_the_display_until_the_light_is_out(void)
{
    aka_pm_view_t view = aka_pm_machine_step(aka_pm_machine_init(0), at(119999, 120));
    TEST_ASSERT_TRUE(view.display_on);
    view = aka_pm_machine_step(view.machine, at(120000 + AKA_PM_DIM_MS, 120));
    TEST_ASSERT_FALSE(view.display_on);
}

// The Wi-Fi setup screen: its password is read off the display while the user
// types on a phone, with no control touched.
static void test_a_screen_the_user_reads_stays_lit_and_then_times_out(void)
{
    aka_pm_conditions_t waiting = at(10000 + AKA_PM_DIM_MS, 10);
    waiting.waiting_for_user = true;
    aka_pm_view_t view = aka_pm_machine_step(aka_pm_machine_init(0), waiting);
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_FULL, view.light);
    waiting.now_ms = 600000;
    view = aka_pm_machine_step(view.machine, waiting);
    TEST_ASSERT_EQUAL(AKA_PM_ACTIVE, view.machine.state);
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_FULL, view.light);
    TEST_ASSERT_TRUE(view.display_on);
    TEST_ASSERT_FALSE(view.sleep_due);

    // The wait is over: the timeout counts from then, not from the last key.
    view = aka_pm_machine_step(view.machine, at(609999, 10));
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_FULL, view.light);
    view = aka_pm_machine_step(view.machine, at(610000, 10));
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_DIM, view.light);
    view = aka_pm_machine_step(view.machine, at(610000 + AKA_PM_DIM_MS, 10));
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_OFF, view.light);
    view = aka_pm_machine_step(view.machine, at(660000, 10));
    TEST_ASSERT_FALSE(view.display_on);
}

// The setup screen may open by a console command, long after the last key.
static void test_a_screen_the_user_reads_wakes_a_dark_display(void)
{
    aka_pm_view_t view = aka_pm_machine_step(aka_pm_machine_init(0), at(90000, 10));
    TEST_ASSERT_FALSE(view.display_on);
    aka_pm_conditions_t waiting = at(90200, 10);
    waiting.waiting_for_user = true;
    view = aka_pm_machine_step(view.machine, waiting);
    TEST_ASSERT_EQUAL(AKA_PM_ACTIVE, view.machine.state);
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_FULL, view.light);
    TEST_ASSERT_TRUE(view.display_on);
}

static void test_the_clock_may_wrap(void)
{
    const uint32_t start = UINT32_MAX - 2000;
    aka_pm_conditions_t later = at(start + 5000, 5);
    later.busy_ms = start;
    const aka_pm_view_t view = aka_pm_machine_step(aka_pm_machine_init(start), later);
    TEST_ASSERT_EQUAL(AKA_PM_DIM, view.machine.state);
}

static void test_the_frequency_follows_the_format(void)
{
    const aka_pm_load_t cd = {.streaming = true, .rate = 44100, .bits = 16};
    TEST_ASSERT_EQUAL(160, aka_pm_max_mhz(cd));
    aka_pm_load_t load = cd;
    load.streaming = false;
    TEST_ASSERT_EQUAL(80, aka_pm_max_mhz(load));
    load = cd;
    load.bits = 24;
    TEST_ASSERT_EQUAL(240, aka_pm_max_mhz(load));
    load = cd;
    load.rate = 96000;
    TEST_ASSERT_EQUAL(240, aka_pm_max_mhz(load));
    load = cd;
    load.bitperfect = true;
    TEST_ASSERT_EQUAL(240, aka_pm_max_mhz(load));
    load = cd;
    load.eq_active = true;
    TEST_ASSERT_EQUAL(240, aka_pm_max_mhz(load));
    load = cd;
    load.underran = true;
    TEST_ASSERT_EQUAL(240, aka_pm_max_mhz(load));
    TEST_ASSERT_EQUAL(240, aka_pm_max_mhz((aka_pm_load_t){.busy = true}));
}

static void test_a_file_over_the_network_gets_the_playing_clock(void)
{
    const aka_pm_load_t moving = {.transfer = true};
    TEST_ASSERT_EQUAL(160, aka_pm_max_mhz(moving));
    aka_pm_load_t load = moving;
    load.rate = 192000; // the format of the last track: nothing plays it now
    load.bits = 24;
    TEST_ASSERT_EQUAL(160, aka_pm_max_mhz(load));
    load = moving;
    load.busy = true;
    TEST_ASSERT_EQUAL(240, aka_pm_max_mhz(load));
    load = moving;
    load.streaming = true;
    load.rate = 96000;
    load.bits = 24;
    TEST_ASSERT_EQUAL(240, aka_pm_max_mhz(load));
}

static void test_the_lock_table_is_read(void)
{
    char line[64];
    aka_pm_lock_line_t lock = {0};
    snprintf(line, sizeof(line), "%-15.15s %-14s  %-5d  %-8d", "audio_awake", "NO_LIGHT_SLEEP", 0,
             1);
    TEST_ASSERT_TRUE(aka_pm_lock_parse(line, &lock));
    TEST_ASSERT_EQUAL_STRING("audio_awake", lock.name);
    TEST_ASSERT_EQUAL_STRING("NO_LIGHT_SLEEP", lock.type);
    TEST_ASSERT_TRUE(aka_pm_lock_blocks_sleep(&lock));

    snprintf(line, sizeof(line), "%-15.15s %-14s  %-5d  %-8d", "rtos0", "CPU_FREQ_MAX", 0, 1);
    TEST_ASSERT_TRUE(aka_pm_lock_parse(line, &lock));
    TEST_ASSERT_FALSE(aka_pm_lock_blocks_sleep(&lock));

    snprintf(line, sizeof(line), "%-15.15s %-14s  %-5s  %-8s", "Name", "Type", "Arg", "Active");
    TEST_ASSERT_FALSE(aka_pm_lock_parse(line, &lock));
    TEST_ASSERT_FALSE(aka_pm_lock_parse("Lock stats:", &lock));
}

// A line as esp_pm_dump_locks() writes it, without profiling.
static aka_pm_lock_line_t dumped(const char *name, const char *type, int held)
{
    char line[64];
    snprintf(line, sizeof(line), "%-15.15s %-14s  %-5d  %-8d", name, type, 0, held);
    aka_pm_lock_line_t lock = {0};
    TEST_ASSERT_TRUE(aka_pm_lock_parse(line, &lock));
    return lock;
}

// The controller takes "btLS" while Bluetooth is on and gives it back when off.
static void test_the_bluetooth_controller_lock_forbids_sleep(void)
{
    const aka_pm_lock_line_t on = dumped("btLS", "NO_LIGHT_SLEEP", 1);
    const aka_pm_lock_line_t off = dumped("btLS", "NO_LIGHT_SLEEP", 0);
    TEST_ASSERT_TRUE(aka_pm_lock_blocks_sleep(&on));
    TEST_ASSERT_FALSE(aka_pm_lock_blocks_sleep(&off));
}

static void test_a_bluetooth_update_holds_until_it_fails(void)
{
    TEST_ASSERT_TRUE(aka_pm_ble_step_holds(AKA_BLE_UPDATE_RECEIVING));
    TEST_ASSERT_TRUE(aka_pm_ble_step_holds(AKA_BLE_UPDATE_INSTALLING));
    TEST_ASSERT_TRUE(aka_pm_ble_step_holds(AKA_BLE_UPDATE_RESTARTING));
    TEST_ASSERT_FALSE(aka_pm_ble_step_holds(AKA_BLE_UPDATE_FAILED));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_idle_goes_dim_dark_display_off_then_sleep);
    RUN_TEST(test_a_key_during_the_transition_to_sleep_cancels_it);
    RUN_TEST(test_playing_never_sleeps_but_the_screen_goes_dark);
    RUN_TEST(test_sleep_waits_for_a_pause_of_a_minute);
    RUN_TEST(test_a_timeout_of_zero_keeps_light_and_display_on);
    RUN_TEST(test_a_long_timeout_keeps_the_display_until_the_light_is_out);
    RUN_TEST(test_a_screen_the_user_reads_stays_lit_and_then_times_out);
    RUN_TEST(test_a_screen_the_user_reads_wakes_a_dark_display);
    RUN_TEST(test_the_clock_may_wrap);
    RUN_TEST(test_the_frequency_follows_the_format);
    RUN_TEST(test_a_file_over_the_network_gets_the_playing_clock);
    RUN_TEST(test_the_lock_table_is_read);
    RUN_TEST(test_the_bluetooth_controller_lock_forbids_sleep);
    RUN_TEST(test_a_bluetooth_update_holds_until_it_fails);
    return UNITY_END();
}
