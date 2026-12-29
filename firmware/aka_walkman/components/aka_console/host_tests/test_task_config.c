// The console must not get in the way of audio: low priority, on core 0.
#include "aka_console_config.h"
#include "unity.h"

// Audio tasks run at this priority or higher.
#define AUDIO_PRIORITY_FLOOR 5

void setUp(void) {}
void tearDown(void) {}

static void test_console_task_priority_is_low(void)
{
    TEST_ASSERT_LESS_THAN_INT(AUDIO_PRIORITY_FLOOR, AKA_CONSOLE_TASK_PRIORITY);
}

static void test_console_task_is_pinned_to_core_0(void)
{
    TEST_ASSERT_EQUAL_INT(0, AKA_CONSOLE_TASK_CORE);
}

static void test_receive_buffer_queues_the_required_lines(void)
{
    TEST_ASSERT_GREATER_OR_EQUAL_INT(4096, AKA_CONSOLE_RX_BUFFER_BYTES);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(16, AKA_CONSOLE_QUEUED_LINES_MIN);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_console_task_priority_is_low);
    RUN_TEST(test_console_task_is_pinned_to_core_0);
    RUN_TEST(test_receive_buffer_queues_the_required_lines);
    return UNITY_END();
}
