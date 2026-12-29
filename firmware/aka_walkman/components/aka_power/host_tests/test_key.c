// Power key and shutdown with a fake pin, clock and KILL line.
#include <string.h>

#include "aka_shutdown.h"
#include "fake_port.h"
#include "host_log.h"
#include "unity.h"

#define POLL_MS 10

static aka_power_key_t key;
static uint32_t now_ms;
static int handler_runs;

static esp_err_t count_handler(void)
{
    handler_runs++;
    return ESP_OK;
}

AKA_SHUTDOWN(count, count_handler, 100);

// Keeps the fake pin at one level while the clock runs.
static void hold_pin(bool pin_low, uint32_t duration_ms)
{
    for (uint32_t elapsed = 0; elapsed < duration_ms; elapsed += POLL_MS) {
        key = aka_power_key_update(key, pin_low, now_ms);
        now_ms += POLL_MS;
    }
}

static void expect_event(int index, aka_event_id_t id, uint32_t hold_ms)
{
    const fake_event_t event = fake_event(index);
    TEST_ASSERT_EQUAL_INT(id, event.id);
    TEST_ASSERT_EQUAL_UINT32(hold_ms, event.payload.key.hold_ms);
}

void setUp(void)
{
    fake_port_reset();
    aka_host_log_reset();
    handler_runs = 0;
    now_ms = 0;
    key = aka_power_key_init(false);
}

void tearDown(void) {}

static void test_boot_press_is_ignored_until_release(void)
{
    key = aka_power_key_init(true);
    hold_pin(true, 5000);
    hold_pin(false, 100);

    TEST_ASSERT_EQUAL_INT(0, fake_event_count());
    TEST_ASSERT_EQUAL_INT(0, fake_cut_count());
    TEST_ASSERT_EQUAL_INT(0, handler_runs);
}

static void test_press_after_the_boot_press_counts(void)
{
    key = aka_power_key_init(true);
    hold_pin(true, 500);
    hold_pin(false, 100);
    hold_pin(true, 200);
    hold_pin(false, 100);

    TEST_ASSERT_EQUAL_INT(2, fake_event_count());
    expect_event(0, AKA_EVENT_PWR_KEY_DOWN, 0);
    expect_event(1, AKA_EVENT_PWR_KEY_UP, 200);
}

static void test_short_press_posts_down_and_up(void)
{
    hold_pin(false, 100);
    hold_pin(true, 200);
    hold_pin(false, 100);

    TEST_ASSERT_EQUAL_INT(2, fake_event_count());
    expect_event(0, AKA_EVENT_PWR_KEY_DOWN, 0);
    expect_event(1, AKA_EVENT_PWR_KEY_UP, 200);
    TEST_ASSERT_EQUAL_INT(0, fake_cut_count());
}

static void test_just_under_3_s_does_not_power_off(void)
{
    hold_pin(true, 2990);
    hold_pin(false, 100);

    TEST_ASSERT_EQUAL_INT(0, fake_cut_count());
    expect_event(1, AKA_EVENT_PWR_KEY_UP, 2990);
}

static void test_3_s_hold_powers_off_once(void)
{
    hold_pin(true, 3000);
    TEST_ASSERT_EQUAL_INT(0, fake_cut_count());
    hold_pin(true, POLL_MS);
    TEST_ASSERT_EQUAL_INT(1, fake_cut_count());
    hold_pin(true, 3000);

    TEST_ASSERT_EQUAL_INT(1, fake_cut_count());
    TEST_ASSERT_EQUAL_INT(1, handler_runs);
    TEST_ASSERT_EQUAL_INT(1, fake_event_count());
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "power: hold 3000 ms, powering off"));
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "power: KILL asserted"));
}

static void test_release_seen_late_still_powers_off(void)
{
    key = aka_power_key_update(key, true, 0);
    key = aka_power_key_update(key, false, 3100);

    TEST_ASSERT_EQUAL_INT(1, fake_cut_count());
    expect_event(1, AKA_EVENT_PWR_KEY_UP, 3100);
}

static void test_hold_survives_the_clock_wrapping(void)
{
    now_ms = UINT32_MAX - 1000;
    hold_pin(true, 2000);
    TEST_ASSERT_EQUAL_INT(0, fake_cut_count());
    hold_pin(true, 1500);
    TEST_ASSERT_EQUAL_INT(1, fake_cut_count());
}

static void test_wait_ends_at_the_hold_deadline(void)
{
    TEST_ASSERT_EQUAL_UINT32(AKA_POWER_NO_DEADLINE, aka_power_key_wait_ms(key, 0));
    key = aka_power_key_update(key, true, 100);
    TEST_ASSERT_EQUAL_UINT32(3000, aka_power_key_wait_ms(key, 100));
    TEST_ASSERT_EQUAL_UINT32(1000, aka_power_key_wait_ms(key, 2100));
    TEST_ASSERT_EQUAL_UINT32(0, aka_power_key_wait_ms(key, 3200));
    key = aka_power_key_update(key, true, 3200);
    TEST_ASSERT_EQUAL_UINT32(AKA_POWER_NO_DEADLINE, aka_power_key_wait_ms(key, 3200));
}

static void test_dry_run_runs_handlers_and_leaves_kill_alone(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_power_off(true));

    TEST_ASSERT_EQUAL_INT(1, handler_runs);
    TEST_ASSERT_EQUAL_INT(0, fake_cut_count());
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "power: shutdown sequence done (dry)"));
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "KILL asserted"));
}

static void test_real_power_off_cuts_after_the_handlers(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_power_off(false));

    TEST_ASSERT_EQUAL_INT(1, fake_cut_count());
    const char *handler = strstr(aka_host_log_text(), "core: shutdown count");
    const char *cut = strstr(aka_host_log_text(), "power: KILL asserted");
    TEST_ASSERT_NOT_NULL(handler);
    TEST_ASSERT_NOT_NULL(cut);
    TEST_ASSERT_TRUE(handler < cut);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_boot_press_is_ignored_until_release);
    RUN_TEST(test_press_after_the_boot_press_counts);
    RUN_TEST(test_short_press_posts_down_and_up);
    RUN_TEST(test_just_under_3_s_does_not_power_off);
    RUN_TEST(test_3_s_hold_powers_off_once);
    RUN_TEST(test_release_seen_late_still_powers_off);
    RUN_TEST(test_hold_survives_the_clock_wrapping);
    RUN_TEST(test_wait_ends_at_the_hold_deadline);
    RUN_TEST(test_dry_run_runs_handlers_and_leaves_kill_alone);
    RUN_TEST(test_real_power_off_cuts_after_the_handlers);
    return UNITY_END();
}
