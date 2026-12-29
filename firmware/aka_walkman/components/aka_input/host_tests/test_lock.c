// The button lock: holding MX4 locks and unlocks.
#include <string.h>

#include "fake_port.h"
#include "host_log.h"
#include "unity.h"

// Ladder voltages, permille. MX1 and MX4 share ladder 0, MX2 and MX3 ladder 1.
#define MX1_DOWN 520
#define MX4_DOWN 640
#define MX1_MX4_DOWN 410
#define MX2_DOWN 520
#define MX3_DOWN 640

void setUp(void)
{
    fake_reset();
    fake_run(50);
    aka_host_log_reset();
}

void tearDown(void) {}

static bool logged(const char *text)
{
    return strstr(aka_host_log_text(), text) != NULL;
}

static void expect_lock_changed(int index, bool locked)
{
    const fake_event_t event = fake_event(index);
    TEST_ASSERT_EQUAL_INT(AKA_EVENT_LOCK_CHANGED, event.id);
    TEST_ASSERT_EQUAL(locked, event.payload.lock.locked);
}

static void test_injected_lock_drops_until_unlocked(void)
{
    fake_message((aka_input_msg_t){.type = AKA_INPUT_MSG_LOG, .value = 1});
    fake_inject(AKA_KEY_MX4, AKA_KEY_LONG, 0);
    TEST_ASSERT_TRUE(logged("input: lock=1"));
    fake_inject(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    TEST_ASSERT_TRUE(logged("input: dropped"));
    TEST_ASSERT_FALSE(logged("key=mx1 evt=press val"));
    fake_inject(AKA_KEY_MX4, AKA_KEY_LONG, 0);
    TEST_ASSERT_TRUE(logged("input: lock=0"));
    fake_inject(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    TEST_ASSERT_TRUE(logged("input: key=mx1 evt=press val=0"));

    TEST_ASSERT_EQUAL_INT(6, fake_event_count());
    fake_expect_key(0, AKA_EVENT_KEY, AKA_KEY_MX4, AKA_KEY_LONG);
    expect_lock_changed(1, true);
    fake_expect_key(2, AKA_EVENT_LOCKED_KEY, AKA_KEY_MX1, AKA_KEY_PRESS);
    fake_expect_key(3, AKA_EVENT_KEY, AKA_KEY_MX4, AKA_KEY_LONG);
    expect_lock_changed(4, false);
    fake_expect_key(5, AKA_EVENT_KEY, AKA_KEY_MX1, AKA_KEY_PRESS);
}

static void test_locked_drops_rotation_and_push(void)
{
    fake_inject(AKA_KEY_MX4, AKA_KEY_LONG, 0);
    fake_clear_events();
    fake_inject(AKA_KEY_ENC, AKA_KEY_ROTATE, 3);
    fake_message((aka_input_msg_t){.type = AKA_INPUT_MSG_PWR_KEY_UP, .value = 200});

    TEST_ASSERT_EQUAL_INT(2, fake_event_count());
    fake_expect_key(0, AKA_EVENT_LOCKED_KEY, AKA_KEY_ENC, AKA_KEY_ROTATE);
    fake_expect_key(1, AKA_EVENT_LOCKED_KEY, AKA_KEY_ENC, AKA_KEY_PUSH);
}

static void test_holding_mx4_locks_and_drops_its_release(void)
{
    fake.ladder[0] = MX4_DOWN;
    fake_run(800);
    fake.ladder[0] = FAKE_RELEASED;
    fake_run(20);

    TEST_ASSERT_EQUAL_INT(4, fake_event_count());
    fake_expect_key(0, AKA_EVENT_KEY, AKA_KEY_MX4, AKA_KEY_PRESS);
    fake_expect_key(1, AKA_EVENT_KEY, AKA_KEY_MX4, AKA_KEY_LONG);
    expect_lock_changed(2, true);
    fake_expect_key(3, AKA_EVENT_LOCKED_KEY, AKA_KEY_MX4, AKA_KEY_RELEASE);
}

static void test_holding_a_top_key_repeats_and_never_locks(void)
{
    static const struct {
        int permille;
        aka_key_id_t key;
    } TOP[] = {{MX2_DOWN, AKA_KEY_MX2}, {MX3_DOWN, AKA_KEY_MX3}};

    for (size_t i = 0; i < sizeof(TOP) / sizeof(TOP[0]); i++) {
        fake_clear_events();
        fake.ladder[1] = TOP[i].permille;
        fake_run(800);
        fake.ladder[1] = FAKE_RELEASED;
        fake_run(20);

        // press, repeat at 500 ms, long, repeat at 650 ms, release
        TEST_ASSERT_EQUAL_INT(5, fake_event_count());
        fake_expect_key(0, AKA_EVENT_KEY, TOP[i].key, AKA_KEY_PRESS);
        fake_expect_key(1, AKA_EVENT_KEY, TOP[i].key, AKA_KEY_REPEAT);
        fake_expect_key(2, AKA_EVENT_KEY, TOP[i].key, AKA_KEY_REPEAT);
        fake_expect_key(3, AKA_EVENT_KEY, TOP[i].key, AKA_KEY_LONG);
        fake_expect_key(4, AKA_EVENT_KEY, TOP[i].key, AKA_KEY_RELEASE);
        TEST_ASSERT_FALSE(logged("input: lock="));
    }
}

static void test_a_key_held_through_the_lock_is_dropped_from_then_on(void)
{
    fake.ladder[0] = MX1_DOWN;
    fake_run(100);
    fake_inject(AKA_KEY_MX4, AKA_KEY_LONG, 0);
    fake_clear_events();
    fake_run(800); // MX1 reaches its long press while locked
    fake.ladder[0] = FAKE_RELEASED;
    fake_run(20);

    TEST_ASSERT_EQUAL_INT(2, fake_event_count());
    fake_expect_key(0, AKA_EVENT_LOCKED_KEY, AKA_KEY_MX1, AKA_KEY_LONG);
    fake_expect_key(1, AKA_EVENT_LOCKED_KEY, AKA_KEY_MX1, AKA_KEY_RELEASE);
}

// Holding play/pause opens the source picker, but not while locked.
static void test_holding_mx1_while_locked_is_only_refused(void)
{
    fake_inject(AKA_KEY_MX4, AKA_KEY_LONG, 0);
    fake_clear_events();
    fake.ladder[0] = MX1_DOWN;
    fake_run(800);
    fake.ladder[0] = FAKE_RELEASED;
    fake_run(20);

    TEST_ASSERT_EQUAL_INT(3, fake_event_count());
    fake_expect_key(0, AKA_EVENT_LOCKED_KEY, AKA_KEY_MX1, AKA_KEY_PRESS);
    fake_expect_key(1, AKA_EVENT_LOCKED_KEY, AKA_KEY_MX1, AKA_KEY_LONG);
    fake_expect_key(2, AKA_EVENT_LOCKED_KEY, AKA_KEY_MX1, AKA_KEY_RELEASE);
}

// Unlocking must not act as "back" when MX4 is let go, and the same goes for a
// key that was pressed while locked.
static void test_presses_from_the_locked_time_stay_silent_after_unlock(void)
{
    fake_inject(AKA_KEY_MX4, AKA_KEY_LONG, 0);
    fake.ladder[0] = MX1_DOWN;
    fake_run(20);
    fake.ladder[0] = MX1_MX4_DOWN;
    fake_run(900); // unlocks
    fake_clear_events();
    fake.ladder[0] = FAKE_RELEASED;
    fake_run(20);
    TEST_ASSERT_EQUAL_INT(0, fake_event_count());

    fake.ladder[0] = MX1_DOWN;
    fake_run(400);
    fake_expect_key(0, AKA_EVENT_KEY, AKA_KEY_MX1, AKA_KEY_PRESS);
}

// No key is held behind an injected event: once unlocked, every one passes.
static void test_injected_events_pass_after_unlock(void)
{
    static const aka_key_action_t ACTIONS[] = {AKA_KEY_RELEASE, AKA_KEY_LONG, AKA_KEY_DOUBLE,
                                               AKA_KEY_REPEAT};
    fake_inject(AKA_KEY_MX4, AKA_KEY_LONG, 0);
    fake_inject(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    fake_inject(AKA_KEY_MX4, AKA_KEY_LONG, 0);
    for (size_t i = 0; i < sizeof(ACTIONS) / sizeof(ACTIONS[0]); i++) {
        fake_clear_events();
        fake_inject(AKA_KEY_MX1, ACTIONS[i], 0);
        TEST_ASSERT_EQUAL_INT(1, fake_event_count());
        fake_expect_key(0, AKA_EVENT_KEY, AKA_KEY_MX1, ACTIONS[i]);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_injected_lock_drops_until_unlocked);
    RUN_TEST(test_locked_drops_rotation_and_push);
    RUN_TEST(test_holding_mx4_locks_and_drops_its_release);
    RUN_TEST(test_holding_a_top_key_repeats_and_never_locks);
    RUN_TEST(test_a_key_held_through_the_lock_is_dropped_from_then_on);
    RUN_TEST(test_holding_mx1_while_locked_is_only_refused);
    RUN_TEST(test_presses_from_the_locked_time_stay_silent_after_unlock);
    RUN_TEST(test_injected_events_pass_after_unlock);
    return UNITY_END();
}
