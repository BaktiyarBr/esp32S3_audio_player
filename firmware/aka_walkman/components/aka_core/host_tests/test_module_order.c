// Modules registered from three separate files run in ascending priority.
#include <string.h>

#include "aka_module.h"
#include "host_log.h"
#include "test_module_order/order_log.h"
#include "unity.h"

static int ran[ORDER_LOG_MAX];
static int ran_count;

void order_log_add(int priority)
{
    if (ran_count < ORDER_LOG_MAX) {
        ran[ran_count++] = priority;
    }
}

void setUp(void)
{
    ran_count = 0;
    aka_host_log_reset();
}

void tearDown(void) {}

static void test_modules_run_in_ascending_priority(void)
{
    const int expected[] = {0, 100, 200};

    int failed = aka_modules_run();

    TEST_ASSERT_EQUAL_INT(0, failed);
    TEST_ASSERT_EQUAL_INT(3, ran_count);
    TEST_ASSERT_EQUAL_INT_ARRAY(expected, ran, 3);
}

static void test_each_module_logs_its_result(void)
{
    aka_modules_run();

    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "core: module early init rc=ESP_OK"));
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "core: module middle init rc=ESP_OK"));
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "core: module late init rc=ESP_OK"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_modules_run_in_ascending_priority);
    RUN_TEST(test_each_module_logs_its_result);
    return UNITY_END();
}
