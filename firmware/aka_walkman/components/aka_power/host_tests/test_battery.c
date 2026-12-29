// Gauge decoding, charge state, battery thresholds and a missing gauge.
#include <string.h>

#include "fake_gauge.h"
#include "fake_port.h"
#include "host_log.h"
#include "unity.h"

static aka_power_battery_t battery;

static void read_gauge(fake_gauge_t gauge)
{
    battery = aka_power_monitor_poll(battery, fake_gauge_read, &gauge);
}

static int count_events(aka_event_id_t id)
{
    int count = 0;
    for (int i = 0; i < fake_event_count(); i++) {
        count += fake_event(i).id == id;
    }
    return count;
}

static int count_log(const char *text)
{
    int count = 0;
    for (const char *at = strstr(aka_host_log_text(), text); at != NULL;
         at = strstr(at + 1, text)) {
        count++;
    }
    return count;
}

void setUp(void)
{
    fake_port_reset();
    aka_host_log_reset();
    battery = aka_power_battery_init();
}

void tearDown(void) {}

static void test_registers_are_decoded(void)
{
    fake_gauge_t gauge = {.vcell = 0xC000, .soc = 0x4280, .crate = 0xFFF6};
    const aka_power_sample_t sample = aka_power_gauge_read(fake_gauge_read, &gauge);

    TEST_ASSERT_TRUE(sample.valid);
    TEST_ASSERT_EQUAL_UINT16(3840, sample.millivolts);
    TEST_ASSERT_EQUAL_UINT8(66, sample.soc_percent);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -2.08f, sample.rate_percent_per_h);
}

static void test_soc_is_capped_at_100(void)
{
    fake_gauge_t gauge = fake_gauge(103, 0);
    TEST_ASSERT_EQUAL_UINT8(100, aka_power_gauge_read(fake_gauge_read, &gauge).soc_percent);
}

static void expect_state(fake_gauge_t gauge, aka_charge_state_t state, int events_so_far)
{
    read_gauge(gauge);
    TEST_ASSERT_EQUAL_INT(state, battery.status.state);
    TEST_ASSERT_EQUAL_INT(events_so_far, count_events(AKA_EVENT_CHARGE_CHANGED));
    if (events_so_far > 0) {
        TEST_ASSERT_EQUAL_INT(state, fake_event(fake_event_count() - 1).payload.charge.state);
    }
}

static void test_charge_states_with_one_event_per_change(void)
{
    TEST_ASSERT_EQUAL_INT(AKA_CHARGE_UNKNOWN, battery.status.state);
    expect_state(fake_gauge(50, 5), AKA_CHARGE_DISCHARGING, 1);
    expect_state(fake_gauge(50, 5), AKA_CHARGE_CHARGING, 2);
    expect_state(fake_gauge(50, 5), AKA_CHARGE_CHARGING, 2);
    expect_state(fake_gauge(99, 0), AKA_CHARGE_FULL, 3);
    expect_state(fake_gauge(50, -8), AKA_CHARGE_DISCHARGING, 4);
    expect_state(fake_gauge_silent(), AKA_CHARGE_UNKNOWN, 5);
    expect_state(fake_gauge_silent(), AKA_CHARGE_UNKNOWN, 5);
}

static void test_one_rising_read_is_not_charging(void)
{
    read_gauge(fake_gauge(50, 5));
    read_gauge(fake_gauge(50, 0));
    read_gauge(fake_gauge(50, 5));
    TEST_ASSERT_EQUAL_INT(AKA_CHARGE_DISCHARGING, battery.status.state);
}

static void test_charging_near_full_is_not_full_yet(void)
{
    read_gauge(fake_gauge(99, 5));
    read_gauge(fake_gauge(99, 5));
    TEST_ASSERT_EQUAL_INT(AKA_CHARGE_CHARGING, battery.status.state);
    read_gauge(fake_gauge(97, 0));
    TEST_ASSERT_EQUAL_INT(AKA_CHARGE_DISCHARGING, battery.status.state);
}

static void test_low_and_critical_fire_once_per_crossing(void)
{
    // soc, then the events expected from that reading
    static const struct {
        int soc;
        int low;
        int critical;
    } steps[] = {
        {12, 0, 0},
        {10, 1, 0},
        {9, 0, 0},
        {3, 0, 1},
        {2, 0, 0},
        {5, 0, 0},
        {6, 0, 0},
        {11, 0, 0},
        // LOW re-arms only above 12, CRITICAL above 5 (6 re-armed it).
        {3, 0, 1},
        {12, 0, 0},
        {10, 0, 0},
        {13, 0, 0},
        {10, 1, 0},
        {4, 0, 0},
        {3, 0, 1},
        {5, 0, 0},
        {3, 0, 0},
    };
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        fake_port_reset();
        read_gauge(fake_gauge(steps[i].soc, -5));
        TEST_ASSERT_EQUAL_INT_MESSAGE(steps[i].low, count_events(AKA_EVENT_BATT_LOW), "BATT_LOW");
        TEST_ASSERT_EQUAL_INT_MESSAGE(steps[i].critical, count_events(AKA_EVENT_BATT_CRITICAL),
                                      "BATT_CRITICAL");
    }
}

static void test_first_reading_of_a_flat_battery_posts_both(void)
{
    read_gauge(fake_gauge(2, -5));
    TEST_ASSERT_EQUAL_INT(1, count_events(AKA_EVENT_BATT_LOW));
    TEST_ASSERT_EQUAL_INT(1, count_events(AKA_EVENT_BATT_CRITICAL));
    const fake_event_t last = fake_event(fake_event_count() - 1);
    TEST_ASSERT_EQUAL_INT8(2, last.payload.batt.soc_percent);
    TEST_ASSERT_EQUAL_UINT16(3800, last.payload.batt.millivolts);
}

static void test_missing_gauge(void)
{
    read_gauge(fake_gauge_silent());
    read_gauge(fake_gauge_silent());

    TEST_ASSERT_EQUAL_INT8(AKA_SOC_UNKNOWN, battery.status.soc_percent);
    TEST_ASSERT_EQUAL_UINT16(0, battery.status.millivolts);
    TEST_ASSERT_EQUAL_INT(AKA_CHARGE_UNKNOWN, battery.status.state);
    TEST_ASSERT_EQUAL_INT(0, fake_event_count());
    TEST_ASSERT_EQUAL_INT(1, count_log("power: fuel gauge missing"));
}

static void test_gauge_lost_again_is_logged_again_and_does_not_rearm(void)
{
    read_gauge(fake_gauge_silent());
    read_gauge(fake_gauge(8, -5));
    read_gauge(fake_gauge_silent());
    read_gauge(fake_gauge(8, -5));

    TEST_ASSERT_EQUAL_INT(2, count_log("power: fuel gauge missing"));
    TEST_ASSERT_EQUAL_INT(1, count_events(AKA_EVENT_BATT_LOW));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_registers_are_decoded);
    RUN_TEST(test_soc_is_capped_at_100);
    RUN_TEST(test_charge_states_with_one_event_per_change);
    RUN_TEST(test_one_rising_read_is_not_charging);
    RUN_TEST(test_charging_near_full_is_not_full_yet);
    RUN_TEST(test_low_and_critical_fire_once_per_crossing);
    RUN_TEST(test_first_reading_of_a_flat_battery_posts_both);
    RUN_TEST(test_missing_gauge);
    RUN_TEST(test_gauge_lost_again_is_logged_again_and_does_not_rearm);
    return UNITY_END();
}
