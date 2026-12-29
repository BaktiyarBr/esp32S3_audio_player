// Two callers at once: the second waits, so nobody reaches "hardware off" while
// the other is still saving state.
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>

#include "aka_shutdown.h"
#include "unity.h"

#define TIMEOUT_MS 2000
#define SAVE_US 100000
#define SECOND_CALL_DELAY_US 30000

static atomic_int saving;
static atomic_int saves;
static atomic_int off_while_saving;

static esp_err_t save_state(void)
{
    atomic_fetch_add(&saving, 1);
    usleep(SAVE_US);
    atomic_fetch_sub(&saving, 1);
    atomic_fetch_add(&saves, 1);
    return ESP_OK;
}

static esp_err_t hardware_off(void)
{
    if (atomic_load(&saving) > 0) {
        atomic_fetch_add(&off_while_saving, 1);
    }
    return ESP_OK;
}

AKA_SHUTDOWN(state, save_state, 0);
AKA_SHUTDOWN(hardware, hardware_off, 300);

static void *shut_down(void *unused)
{
    (void)unused;
    aka_shutdown_run(TIMEOUT_MS);
    return NULL;
}

void setUp(void) {}
void tearDown(void) {}

static void test_second_caller_waits_for_the_first(void)
{
    pthread_t first;
    pthread_t second;

    TEST_ASSERT_EQUAL_INT(0, pthread_create(&first, NULL, shut_down, NULL));
    usleep(SECOND_CALL_DELAY_US);
    TEST_ASSERT_EQUAL_INT(0, pthread_create(&second, NULL, shut_down, NULL));
    pthread_join(first, NULL);
    pthread_join(second, NULL);

    TEST_ASSERT_EQUAL_INT(2, atomic_load(&saves));
    TEST_ASSERT_EQUAL_INT(0, atomic_load(&off_while_saving));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_second_caller_waits_for_the_first);
    return UNITY_END();
}
