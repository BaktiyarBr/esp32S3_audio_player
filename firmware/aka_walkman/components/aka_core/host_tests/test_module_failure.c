// A module that fails is logged and counted; the others still run.
#include <string.h>

#include "aka_module.h"
#include "host_log.h"
#include "unity.h"

static int good_runs;

static esp_err_t good_init(void)
{
    good_runs++;
    return ESP_OK;
}

static esp_err_t broken_init(void)
{
    return ESP_FAIL;
}

AKA_MODULE(before, good_init, 10);
AKA_MODULE(broken, broken_init, 20);
AKA_MODULE(after, good_init, 30);

void setUp(void)
{
    good_runs = 0;
    aka_host_log_reset();
}

void tearDown(void) {}

static void test_failure_does_not_stop_the_other_modules(void)
{
    int failed = aka_modules_run();

    TEST_ASSERT_EQUAL_INT(1, failed);
    TEST_ASSERT_EQUAL_INT(2, good_runs);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "core: module broken init rc=ESP_FAIL"));
}

static void test_boot_report_prints_boot_ok_then_degraded(void)
{
    aka_boot_report(aka_modules_run());

    const char *ok = strstr(aka_host_log_text(), "aka_walkman: boot ok");
    TEST_ASSERT_NOT_NULL(ok);
    TEST_ASSERT_NOT_NULL(strstr(ok, "aka_walkman: degraded modules=1"));
}

static void test_clean_boot_report_has_no_degraded_line(void)
{
    aka_boot_report(0);

    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "aka_walkman: boot ok"));
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "degraded"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_failure_does_not_stop_the_other_modules);
    RUN_TEST(test_boot_report_prints_boot_ok_then_degraded);
    RUN_TEST(test_clean_boot_report_has_no_degraded_line);
    return UNITY_END();
}
