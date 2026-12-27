// The wait for the player's writers, against a fake clock and a fake writer.
#include "aka_msc_writers.h"
#include "unity.h"

#define QUIET_MS 500
#define TIMEOUT_MS 5000

static uint32_t now_ms;
static uint32_t writes_from;
static uint32_t writes_until;

static bool writing(void)
{
    return now_ms >= writes_from && now_ms < writes_until;
}

static void sleep_ms(uint32_t ms)
{
    now_ms += ms;
}

void setUp(void)
{
    now_ms = 0;
    writes_from = 0;
    writes_until = 0;
}

void tearDown(void) {}

static bool wait_for_writers(void)
{
    return aka_msc_writers_wait(writing, sleep_ms, QUIET_MS, TIMEOUT_MS);
}

static void test_quiet_card_waits_the_quiet_time(void)
{
    TEST_ASSERT_TRUE(wait_for_writers());
    TEST_ASSERT_UINT32_WITHIN(AKA_MSC_WRITERS_POLL_MS, QUIET_MS, now_ms);
}

// A save that starts a moment after the player stopped is waited for.
static void test_writer_that_starts_late_is_waited_for(void)
{
    writes_from = 200;
    writes_until = 900;
    TEST_ASSERT_TRUE(wait_for_writers());
    TEST_ASSERT_UINT32_WITHIN(AKA_MSC_WRITERS_POLL_MS, 900 + QUIET_MS, now_ms);
}

static void test_writer_that_never_ends_times_out(void)
{
    writes_until = UINT32_MAX;
    TEST_ASSERT_FALSE(wait_for_writers());
    TEST_ASSERT_UINT32_WITHIN(2 * AKA_MSC_WRITERS_POLL_MS, TIMEOUT_MS, now_ms);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_quiet_card_waits_the_quiet_time);
    RUN_TEST(test_writer_that_starts_late_is_waited_for);
    RUN_TEST(test_writer_that_never_ends_times_out);
    return UNITY_END();
}
