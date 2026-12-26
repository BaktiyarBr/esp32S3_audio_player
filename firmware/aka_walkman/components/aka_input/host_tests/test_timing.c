// Press, release, long, double, repeat and the encoder push, with a fake clock.
#include "fake_port.h"
#include "unity.h"

// Ladder voltages, permille.
#define MX1_DOWN 520
#define MX3_DOWN 520
// Debounce delays press and release alike, by two samples.
#define SETTLE_MS 20

void setUp(void)
{
    fake_reset();
    fake_run(100);
}

void tearDown(void) {}

static void hold_ladder(int ladder, int permille, uint32_t duration_ms)
{
    fake.ladder[ladder] = permille;
    fake_run(duration_ms);
    fake.ladder[ladder] = FAKE_RELEASED;
    fake_run(SETTLE_MS);
}

static void expect_mx1(int index, aka_key_action_t action)
{
    fake_expect_key(index, AKA_EVENT_KEY, AKA_KEY_MX1, action);
}

static void test_short_press(void)
{
    hold_ladder(0, MX1_DOWN, 100);

    TEST_ASSERT_EQUAL_INT(2, fake_event_count());
    expect_mx1(0, AKA_KEY_PRESS);
    expect_mx1(1, AKA_KEY_RELEASE);
    TEST_ASSERT_EQUAL_UINT32(100, fake_event(1).at_ms - fake_event(0).at_ms);
}

static void test_long_press(void)
{
    hold_ladder(0, MX1_DOWN, 800);

    TEST_ASSERT_EQUAL_INT(3, fake_event_count());
    expect_mx1(0, AKA_KEY_PRESS);
    expect_mx1(1, AKA_KEY_LONG);
    expect_mx1(2, AKA_KEY_RELEASE);
    TEST_ASSERT_EQUAL_UINT32(700, fake_event(1).at_ms - fake_event(0).at_ms);
}

static void test_two_presses_200_ms_apart_are_a_double(void)
{
    hold_ladder(0, MX1_DOWN, 80);
    fake_run(200 - 80 - SETTLE_MS);
    hold_ladder(0, MX1_DOWN, 80);

    TEST_ASSERT_EQUAL_INT(5, fake_event_count());
    expect_mx1(0, AKA_KEY_PRESS);
    expect_mx1(1, AKA_KEY_RELEASE);
    expect_mx1(2, AKA_KEY_PRESS);
    expect_mx1(3, AKA_KEY_DOUBLE);
    expect_mx1(4, AKA_KEY_RELEASE);
}

static void test_presses_over_300_ms_apart_are_not_a_double(void)
{
    hold_ladder(0, MX1_DOWN, 80);
    fake_run(305 - 80 - SETTLE_MS);
    hold_ladder(0, MX1_DOWN, 80);

    TEST_ASSERT_EQUAL_INT(4, fake_event_count());
    expect_mx1(2, AKA_KEY_PRESS);
    expect_mx1(3, AKA_KEY_RELEASE);
}

static void test_a_third_press_is_not_a_second_double(void)
{
    for (int i = 0; i < 3; i++) {
        hold_ladder(0, MX1_DOWN, 50);
        fake_run(30);
    }
    int doubles = 0;
    for (int i = 0; i < fake_event_count(); i++) {
        doubles += fake_event(i).payload.key.action == AKA_KEY_DOUBLE;
    }
    TEST_ASSERT_EQUAL_INT(1, doubles);
}

// MX3 scrolls, so it repeats; it also reports the long press once.
static void test_scroll_key_held_2_s_repeats_from_500_ms_every_150_ms(void)
{
    hold_ladder(1, MX3_DOWN, 2000);

    const uint32_t pressed_ms = fake_event(0).at_ms;
    fake_expect_key(0, AKA_EVENT_KEY, AKA_KEY_MX3, AKA_KEY_PRESS);
    uint32_t expected_ms = 500;
    int longs = 0;
    for (int i = 1; i < fake_event_count() - 1; i++) {
        const fake_event_t event = fake_event(i);
        if (event.payload.key.action == AKA_KEY_LONG) {
            TEST_ASSERT_EQUAL_UINT32(700, event.at_ms - pressed_ms);
            longs++;
            continue;
        }
        fake_expect_key(i, AKA_EVENT_KEY, AKA_KEY_MX3, AKA_KEY_REPEAT);
        TEST_ASSERT_EQUAL_UINT32(expected_ms, event.at_ms - pressed_ms);
        expected_ms += 150;
    }
    TEST_ASSERT_EQUAL_INT(1, longs);
    TEST_ASSERT_EQUAL_UINT32(2000, expected_ms); // 500 .. 1850
    fake_expect_key(fake_event_count() - 1, AKA_EVENT_KEY, AKA_KEY_MX3, AKA_KEY_RELEASE);
}

// The timing itself, for any key that is told to repeat.
static void test_mx1_repeats_only_when_told_to(void)
{
    aka_input_key_t key = {0};
    int repeats = 0;
    for (uint32_t now = 0; now < 2000; now += 5) {
        const aka_input_key_step_t step = aka_input_key_update(key, true, true, now);
        key = step.key;
        for (int i = 0; i < step.count; i++) {
            if (step.actions[i] == AKA_KEY_REPEAT) {
                TEST_ASSERT_EQUAL_UINT32(500 + 150 * repeats, now);
                repeats++;
            }
        }
    }
    TEST_ASSERT_EQUAL_INT(10, repeats);

    hold_ladder(0, MX1_DOWN, 2000);
    TEST_ASSERT_EQUAL_INT(3, fake_event_count()); // press, long, release
}

static void test_tactile_button_press(void)
{
    fake.tactile_down = true;
    fake_run(100);
    fake.tactile_down = false;
    fake_run(SETTLE_MS);

    TEST_ASSERT_EQUAL_INT(2, fake_event_count());
    fake_expect_key(0, AKA_EVENT_KEY, AKA_KEY_SRC, AKA_KEY_PRESS);
    fake_expect_key(1, AKA_EVENT_KEY, AKA_KEY_SRC, AKA_KEY_RELEASE);
}

static void test_tactile_glitch_shorter_than_the_debounce_is_ignored(void)
{
    fake.tactile_down = true;
    fake_run(4);
    fake.tactile_down = false;
    fake_run(SETTLE_MS);

    TEST_ASSERT_EQUAL_INT(0, fake_event_count());
}

static void push(uint32_t hold_ms)
{
    fake_message((aka_input_msg_t){.type = AKA_INPUT_MSG_PWR_KEY_UP, .value = hold_ms});
}

static void test_encoder_push_by_hold_time(void)
{
    push(200);
    push(1000);
    push(3100);

    TEST_ASSERT_EQUAL_INT(2, fake_event_count());
    fake_expect_key(0, AKA_EVENT_KEY, AKA_KEY_ENC, AKA_KEY_PUSH);
    fake_expect_key(1, AKA_EVENT_KEY, AKA_KEY_ENC, AKA_KEY_LONG);
}

static void test_encoder_push_limits(void)
{
    push(699);
    push(700);
    push(2999);
    push(3000);

    TEST_ASSERT_EQUAL_INT(3, fake_event_count());
    fake_expect_key(0, AKA_EVENT_KEY, AKA_KEY_ENC, AKA_KEY_PUSH);
    fake_expect_key(1, AKA_EVENT_KEY, AKA_KEY_ENC, AKA_KEY_LONG);
    fake_expect_key(2, AKA_EVENT_KEY, AKA_KEY_ENC, AKA_KEY_LONG);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_short_press);
    RUN_TEST(test_long_press);
    RUN_TEST(test_two_presses_200_ms_apart_are_a_double);
    RUN_TEST(test_presses_over_300_ms_apart_are_not_a_double);
    RUN_TEST(test_a_third_press_is_not_a_second_double);
    RUN_TEST(test_scroll_key_held_2_s_repeats_from_500_ms_every_150_ms);
    RUN_TEST(test_mx1_repeats_only_when_told_to);
    RUN_TEST(test_tactile_button_press);
    RUN_TEST(test_tactile_glitch_shorter_than_the_debounce_is_ignored);
    RUN_TEST(test_encoder_push_by_hold_time);
    RUN_TEST(test_encoder_push_limits);
    return UNITY_END();
}
