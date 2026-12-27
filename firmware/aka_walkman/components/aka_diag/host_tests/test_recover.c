// The recovery from audio faults with a fake DAC.
#include <string.h>

#include "aka_diag_priv.h"
#include "host_log.h"
#include "unity.h"

static struct {
    bool dac_acks; // at the next restart
    int restarts;
    int stops;
    char error[8];
    uint32_t now_ms;
} fake;

esp_err_t aka_diag_port_restart(void)
{
    fake.restarts++;
    fake.now_ms += 100; // the DAC takes a while
    return fake.dac_acks ? ESP_OK : ESP_ERR_NOT_FOUND;
}

void aka_diag_port_stop(void)
{
    fake.stops++;
}

void aka_diag_port_show_error(const char *code)
{
    snprintf(fake.error, sizeof(fake.error), "%s", code);
}

uint32_t aka_diag_port_now_ms(void)
{
    return fake.now_ms;
}

static aka_diag_recover_t state;

void setUp(void)
{
    memset(&fake, 0, sizeof(fake));
    fake.dac_acks = true;
    state = (aka_diag_recover_t){0};
    aka_host_log_reset();
}

void tearDown(void)
{
}

static void fault_at(uint32_t ms)
{
    fake.now_ms = ms;
    state = aka_diag_recover(state, ms);
}

static bool logged(const char *text)
{
    return strstr(aka_host_log_text(), text) != NULL;
}

// E-6, first case: the DAC does not answer once, then does.
static void test_one_fault_is_recovered(void)
{
    fault_at(5000);
    TEST_ASSERT_EQUAL_INT(1, fake.restarts);
    TEST_ASSERT_TRUE(logged("recover: dac reinit ok"));
    TEST_ASSERT_EQUAL_INT(0, fake.stops);
    TEST_ASSERT_EQUAL_STRING("", fake.error);
}

// E-6, second case: twice within 30 s.
static void test_second_fault_within_30_s_stops(void)
{
    fault_at(5000);
    fault_at(34999);
    TEST_ASSERT_EQUAL_INT(1, fake.restarts);
    TEST_ASSERT_EQUAL_INT(1, fake.stops);
    TEST_ASSERT_EQUAL_STRING("E02", fake.error);
}

static void test_failed_restart_is_the_second_failure(void)
{
    fake.dac_acks = false;
    fault_at(5000);
    TEST_ASSERT_EQUAL_INT(1, fake.restarts);
    TEST_ASSERT_TRUE(logged("recover: dac reinit fail"));
    TEST_ASSERT_EQUAL_INT(1, fake.stops);
    TEST_ASSERT_EQUAL_STRING("E02", fake.error);
}

static void test_a_fault_after_30_s_is_a_new_first(void)
{
    fault_at(5000);
    fault_at(35000);
    TEST_ASSERT_EQUAL_INT(2, fake.restarts);
    TEST_ASSERT_EQUAL_INT(0, fake.stops);
}

static void test_fault_raised_during_the_restart_is_the_same_glitch(void)
{
    fault_at(5000); // the restart ends at 5100
    state = aka_diag_recover(state, 5050);
    state = aka_diag_recover(state, 5100);
    TEST_ASSERT_EQUAL_INT(1, fake.restarts);
    TEST_ASSERT_EQUAL_INT(0, fake.stops);
    fault_at(5300); // and this one is not
    TEST_ASSERT_EQUAL_INT(1, fake.stops);
}

static void test_clock_that_wraps(void)
{
    fault_at(UINT32_MAX - 1000);
    fault_at(2000);
    TEST_ASSERT_EQUAL_INT(1, fake.restarts);
    TEST_ASSERT_EQUAL_INT(1, fake.stops);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_one_fault_is_recovered);
    RUN_TEST(test_second_fault_within_30_s_stops);
    RUN_TEST(test_failed_restart_is_the_second_failure);
    RUN_TEST(test_a_fault_after_30_s_is_a_new_first);
    RUN_TEST(test_fault_raised_during_the_restart_is_the_same_glitch);
    RUN_TEST(test_clock_that_wraps);
    return UNITY_END();
}
