// The low-battery policy.
#include "aka_pm_priv.h"
#include "unity.h"

static aka_pm_battery_t battery;
static int limits;
static int warnings;
static int cancels;
static int power_offs;

void setUp(void)
{
    battery = (aka_pm_battery_t){0};
    limits = warnings = cancels = power_offs = 0;
}

void tearDown(void) {}

static void take(aka_pm_battery_step_t step)
{
    battery = step.battery;
    limits += step.limit;
    warnings += step.warn;
    cancels += step.cancel;
    power_offs += step.power_off;
}

static void reading(int soc, int mv, aka_charge_state_t state, uint32_t now_ms)
{
    const aka_pm_reading_t value = {
        .soc_percent = (int8_t)soc, .millivolts = (uint16_t)mv, .state = state};
    take(aka_pm_battery_reading(battery, value, now_ms));
    take(aka_pm_battery_tick(battery, now_ms));
}

static void low(uint32_t now_ms)
{
    reading(2, 3400, AKA_CHARGE_DISCHARGING, now_ms);
}

// E-5
static void test_low_then_critical_then_charging(void)
{
    take(aka_pm_battery_low(battery));
    take(aka_pm_battery_low(battery));
    TEST_ASSERT_EQUAL(1, limits);
    TEST_ASSERT_FALSE(battery.counting);
    TEST_ASSERT_EQUAL(80, aka_pm_limit_volume(battery.limited, 100));
    TEST_ASSERT_EQUAL(80, aka_pm_limit_volume(battery.limited, 81));
    TEST_ASSERT_EQUAL(50, aka_pm_limit_volume(battery.limited, 50)); // never raised
    TEST_ASSERT_EQUAL(101, aka_pm_limit_volume(battery.limited, 101)); // to be refused
    TEST_ASSERT_EQUAL(100, aka_pm_limit_volume(false, 100));

    take(aka_pm_battery_critical(battery, false, 1000));
    TEST_ASSERT_EQUAL(1, warnings);
    TEST_ASSERT_TRUE(battery.counting);

    take(aka_pm_battery_charging(battery));
    TEST_ASSERT_EQUAL(1, cancels);
    TEST_ASSERT_FALSE(battery.counting);
    reading(2, 3400, AKA_CHARGE_CHARGING, 20000);
    TEST_ASSERT_EQUAL(0, power_offs);
}

static void test_three_low_readings_and_ten_seconds_switch_off(void)
{
    take(aka_pm_battery_critical(battery, false, 0));
    low(0);
    low(5000);
    take(aka_pm_battery_tick(battery, 10000));
    TEST_ASSERT_EQUAL(0, power_offs);
    low(10000);
    TEST_ASSERT_EQUAL(1, power_offs);
    low(15000);
    TEST_ASSERT_EQUAL(1, power_offs);
}

static void test_no_power_off_before_the_warning_is_over(void)
{
    take(aka_pm_battery_critical(battery, false, 0));
    low(1);
    low(2);
    low(3);
    take(aka_pm_battery_tick(battery, AKA_PM_COUNTDOWN_MS - 1));
    TEST_ASSERT_EQUAL(0, power_offs);
    take(aka_pm_battery_tick(battery, AKA_PM_COUNTDOWN_MS));
    TEST_ASSERT_EQUAL(1, power_offs);
}

static void test_one_bad_reading_cancels(void)
{
    take(aka_pm_battery_critical(battery, false, 0));
    low(0);
    reading(60, 3900, AKA_CHARGE_DISCHARGING, 5000);
    low(10000);
    low(15000);
    low(20000);
    TEST_ASSERT_EQUAL(1, cancels);
    TEST_ASSERT_EQUAL(0, power_offs);
}

static void test_a_missing_reading_starts_the_count_again(void)
{
    take(aka_pm_battery_critical(battery, false, 0));
    low(0);
    low(5000);
    reading(AKA_SOC_UNKNOWN, 0, AKA_CHARGE_UNKNOWN, 10000);
    low(15000);
    low(20000);
    TEST_ASSERT_EQUAL(0, power_offs);
    low(25000);
    TEST_ASSERT_EQUAL(1, power_offs);
}

static void test_a_countdown_that_was_interrupted_warns_again(void)
{
    take(aka_pm_battery_critical(battery, false, 0));
    low(0);
    reading(4, 3400, AKA_CHARGE_DISCHARGING, 5000);
    TEST_ASSERT_FALSE(battery.counting);
    low(600000); // much later: a new warning and a new 10 s, not at once
    TEST_ASSERT_EQUAL(2, warnings);
    low(605000);
    TEST_ASSERT_EQUAL(0, power_offs);
    low(610000);
    TEST_ASSERT_EQUAL(1, power_offs);
}

static void test_implausible_voltages_do_not_count(void)
{
    take(aka_pm_battery_critical(battery, false, 0));
    for (uint32_t i = 0; i < 6; i++) {
        reading(0, 0, AKA_CHARGE_DISCHARGING, i * 5000);
        reading(1, 4100, AKA_CHARGE_DISCHARGING, i * 5000 + 1);
    }
    TEST_ASSERT_EQUAL(0, power_offs);
}

static void test_readings_without_a_critical_event_never_switch_off(void)
{
    for (uint32_t i = 0; i < 10; i++) {
        low(i * 5000);
    }
    TEST_ASSERT_EQUAL(0, power_offs);
}

static void test_unplugging_while_still_empty_starts_again(void)
{
    take(aka_pm_battery_critical(battery, true, 0));
    TEST_ASSERT_EQUAL(0, warnings);
    low(5000);
    TEST_ASSERT_EQUAL(1, warnings);
    low(10000);
    low(15000);
    TEST_ASSERT_EQUAL(1, power_offs);
}

static void test_the_limit_ends_when_the_battery_has_recovered(void)
{
    take(aka_pm_battery_low(battery));
    reading(12, 3800, AKA_CHARGE_CHARGING, 0);
    reading(12, 3800, AKA_CHARGE_DISCHARGING, 1);
    TEST_ASSERT_TRUE(battery.limited);
    reading(13, 3800, AKA_CHARGE_CHARGING, 2);
    TEST_ASSERT_FALSE(battery.limited);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_low_then_critical_then_charging);
    RUN_TEST(test_three_low_readings_and_ten_seconds_switch_off);
    RUN_TEST(test_no_power_off_before_the_warning_is_over);
    RUN_TEST(test_one_bad_reading_cancels);
    RUN_TEST(test_a_missing_reading_starts_the_count_again);
    RUN_TEST(test_a_countdown_that_was_interrupted_warns_again);
    RUN_TEST(test_implausible_voltages_do_not_count);
    RUN_TEST(test_readings_without_a_critical_event_never_switch_off);
    RUN_TEST(test_unplugging_while_still_empty_starts_again);
    RUN_TEST(test_the_limit_ends_when_the_battery_has_recovered);
    return UNITY_END();
}
