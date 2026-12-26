// Shutdown handlers run in priority order; one that overruns the time budget
// is logged and does not stop the later ones.
#include <string.h>
#include <unistd.h>

#include "aka_shutdown.h"
#include "host_log.h"
#include "unity.h"

#define TIMEOUT_MS 200
#define OVERRUN_US 600000
#define MAX_RUNS 8

static int ran[MAX_RUNS];
static int ran_count;

static void record(int priority)
{
    if (ran_count < MAX_RUNS) {
        ran[ran_count++] = priority;
    }
}

static esp_err_t hardware_off(void)
{
    record(300);
    return ESP_OK;
}

static esp_err_t save_state(void)
{
    record(0);
    return ESP_FAIL;
}

static esp_err_t slow_audio(void)
{
    record(100);
    usleep(OVERRUN_US);
    return ESP_OK;
}

AKA_SHUTDOWN(hardware, hardware_off, 300);
AKA_SHUTDOWN(state, save_state, 0);
AKA_SHUTDOWN(audio, slow_audio, 100);

void setUp(void)
{
    ran_count = 0;
    aka_host_log_reset();
}

void tearDown(void) {}

static void test_order_and_timeout(void)
{
    const int expected[] = {0, 100, 300};

    aka_shutdown_run(TIMEOUT_MS);

    TEST_ASSERT_EQUAL_INT(3, ran_count);
    TEST_ASSERT_EQUAL_INT_ARRAY(expected, ran, 3);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "core: shutdown state rc=ESP_FAIL"));
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "core: shutdown timeout audio"));
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "core: shutdown hardware rc=ESP_OK"));
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "core: shutdown audio rc="));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_order_and_timeout);
    return UNITY_END();
}
