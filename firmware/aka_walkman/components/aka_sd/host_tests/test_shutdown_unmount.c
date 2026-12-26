// The shutdown registry unmounts a mounted card exactly once.
#include <string.h>

#include "aka_sd.h"
#include "aka_shutdown.h"
#include "fake_port.h"
#include "host_log.h"
#include "unity.h"

#define TIMEOUT_MS 1000

void setUp(void)
{
    fake_port_reset();
}

void tearDown(void) {}

static void test_shutdown_unmounts_once(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_sd_mount());

    aka_shutdown_run(TIMEOUT_MS);
    aka_shutdown_run(TIMEOUT_MS); // a second run finds nothing mounted

    TEST_ASSERT_FALSE(aka_sd_is_mounted());
    TEST_ASSERT_EQUAL_INT(1, fake_calls.flushes);
    TEST_ASSERT_EQUAL_INT(1, fake_calls.closes);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "core: shutdown aka_sd rc=ESP_OK"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_shutdown_unmounts_once);
    return UNITY_END();
}
