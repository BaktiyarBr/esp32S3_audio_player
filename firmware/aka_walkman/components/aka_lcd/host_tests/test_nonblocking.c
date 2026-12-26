// A flush runs in the caller's task, returns once its transfers are done and
// takes no lock but the driver's own, which it releases.
#include <pthread.h>
#include <time.h>

#include "aka_lcd_priv.h"
#include "fake_port.h"
#include "unity.h"

#define TRANSFER_US 3000
// Far above two transfers, so that a loaded machine does not fail the test.
#define LIMIT_US 500000

typedef struct {
    esp_err_t result;
    int64_t took_us;
    int transfers_at_return;
    bool locked_at_return;
} outcome_t;

void setUp(void) {}
void tearDown(void) {}

static int64_t monotonic_us(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000000 + now.tv_nsec / 1000;
}

static void *flush_task(void *arg)
{
    outcome_t *outcome = arg;
    const int64_t start = monotonic_us();
    outcome->result = aka_lcd_flush();
    outcome->took_us = monotonic_us() - start;
    outcome->transfers_at_return = fake.transfers;
    outcome->locked_at_return = fake.locked;
    return NULL;
}

static void test_flush_returns_after_the_transfer(void)
{
    fake_port_reset();
    TEST_ASSERT_EQUAL(ESP_OK, aka_lcd_start());
    aka_lcd_pixel(0, 0, true);
    fake_port_reset();
    fake.send_delay_us = TRANSFER_US;

    outcome_t outcome = {0};
    pthread_t task;
    TEST_ASSERT_EQUAL(0, pthread_create(&task, NULL, flush_task, &outcome));
    TEST_ASSERT_EQUAL(0, pthread_join(task, NULL));

    // The address and the one changed byte.
    TEST_ASSERT_EQUAL(ESP_OK, outcome.result);
    TEST_ASSERT_EQUAL(2, outcome.transfers_at_return);
    TEST_ASSERT_TRUE(outcome.took_us >= 2 * TRANSFER_US);
    TEST_ASSERT_TRUE(outcome.took_us < LIMIT_US);
    TEST_ASSERT_EQUAL(1, fake.locks);
    TEST_ASSERT_EQUAL(1, fake.unlocks);
    TEST_ASSERT_FALSE(outcome.locked_at_return);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_flush_returns_after_the_transfer);
    return UNITY_END();
}
