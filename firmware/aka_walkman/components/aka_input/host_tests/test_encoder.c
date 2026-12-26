// The quadrature decoder and its acceleration, fed with pin sequences.
#include "fake_port.h"
#include "unity.h"

// Levels A << 1 | B through one detent, starting from both high.
static const uint8_t CLOCKWISE[] = {1, 0, 2, 3};
static const uint8_t COUNTERCLOCKWISE[] = {2, 0, 1, 3};

typedef struct {
    int events;
    int steps; // signs only
    int last_value;
} tally_t;

static aka_input_encoder_t encoder;
static uint32_t now_ms;

static void feed(tally_t *tally, uint8_t ab)
{
    const aka_input_encoder_step_t step = aka_input_encoder_update(encoder, ab, now_ms);
    encoder = step.encoder;
    if (step.value != 0) {
        tally->events++;
        tally->steps += step.value > 0 ? 1 : -1;
        tally->last_value = step.value;
    }
}

// `count` detents, one every `period_ms`. With bounce, every transition goes
// there, back and there again.
static tally_t turn(const uint8_t *sequence, int count, uint32_t period_ms, bool bounce)
{
    tally_t tally = {0};
    for (int i = 0; i < count; i++) {
        for (int quarter = 0; quarter < 4; quarter++) {
            const uint8_t before = encoder.ab;
            feed(&tally, sequence[quarter]);
            if (bounce) {
                feed(&tally, before);
                feed(&tally, sequence[quarter]);
            }
        }
        now_ms += period_ms;
    }
    return tally;
}

void setUp(void)
{
    encoder = aka_input_encoder_init(AKA_INPUT_ENC_DETENT);
    now_ms = 1000;
}

void tearDown(void) {}

static void test_20_clean_steps_each_way(void)
{
    const tally_t cw = turn(CLOCKWISE, 20, 200, false);
    TEST_ASSERT_EQUAL_INT(20, cw.events);
    TEST_ASSERT_EQUAL_INT(20, cw.steps);
    TEST_ASSERT_EQUAL_INT(1, cw.last_value);

    const tally_t ccw = turn(COUNTERCLOCKWISE, 20, 200, false);
    TEST_ASSERT_EQUAL_INT(20, ccw.events);
    TEST_ASSERT_EQUAL_INT(-20, ccw.steps);
    TEST_ASSERT_EQUAL_INT(-1, ccw.last_value);
}

static void test_bounce_adds_no_step(void)
{
    const tally_t cw = turn(CLOCKWISE, 20, 200, true);
    TEST_ASSERT_EQUAL_INT(20, cw.events);
    TEST_ASSERT_EQUAL_INT(20, cw.steps);

    const tally_t ccw = turn(COUNTERCLOCKWISE, 20, 200, true);
    TEST_ASSERT_EQUAL_INT(20, ccw.events);
    TEST_ASSERT_EQUAL_INT(-20, ccw.steps);
}

static void test_bounce_on_one_pin_at_rest_is_no_step(void)
{
    tally_t tally = {0};
    for (int i = 0; i < 50; i++) {
        feed(&tally, 1);
        feed(&tally, 3);
        feed(&tally, 2);
        feed(&tally, 3);
    }
    TEST_ASSERT_EQUAL_INT(0, tally.events);
}

static void test_turning_half_way_and_back_is_no_step(void)
{
    tally_t tally = {0};
    feed(&tally, 1);
    feed(&tally, 0);
    feed(&tally, 1);
    feed(&tally, 3);
    TEST_ASSERT_EQUAL_INT(0, tally.events);
}

static void test_one_missed_transition_keeps_the_step(void)
{
    tally_t tally = {0};
    feed(&tally, 1);
    feed(&tally, 2); // 0 was missed
    feed(&tally, 3);
    TEST_ASSERT_EQUAL_INT(1, tally.events);
    TEST_ASSERT_EQUAL_INT(1, tally.steps);
}

static void test_30_steps_a_second_loses_nothing(void)
{
    const tally_t tally = turn(CLOCKWISE, 30, 33, true);
    TEST_ASSERT_EQUAL_INT(30, tally.events);
    TEST_ASSERT_EQUAL_INT(30, tally.steps);
    TEST_ASSERT_EQUAL_INT(4, tally.last_value);
}

static int factor_at(uint32_t period_ms)
{
    setUp();
    return turn(CLOCKWISE, 5, period_ms, false).last_value;
}

static void test_acceleration_follows_the_speed(void)
{
    TEST_ASSERT_EQUAL_INT(1, factor_at(200)); // 5 steps/s
    TEST_ASSERT_EQUAL_INT(1, factor_at(125)); // 8, not more than 8
    TEST_ASSERT_EQUAL_INT(2, factor_at(100)); // 10
    TEST_ASSERT_EQUAL_INT(2, factor_at(63));  // just under 16
    TEST_ASSERT_EQUAL_INT(4, factor_at(50));  // 20
    TEST_ASSERT_EQUAL_INT(4, factor_at(25));  // 40
}

static void test_first_step_and_a_reversal_are_not_accelerated(void)
{
    TEST_ASSERT_EQUAL_INT(1, turn(CLOCKWISE, 1, 20, false).last_value);
    TEST_ASSERT_EQUAL_INT(4, turn(CLOCKWISE, 1, 20, false).last_value);
    TEST_ASSERT_EQUAL_INT(-1, turn(COUNTERCLOCKWISE, 1, 20, false).last_value);
    TEST_ASSERT_EQUAL_INT(-4, turn(COUNTERCLOCKWISE, 1, 20, false).last_value);
}

static void test_engine_posts_rotation_events(void)
{
    fake_reset();
    for (int quarter = 0; quarter < 4; quarter++) {
        fake_message((aka_input_msg_t){.type = AKA_INPUT_MSG_ENCODER,
                                       .value = COUNTERCLOCKWISE[quarter]});
    }
    TEST_ASSERT_EQUAL_INT(1, fake_event_count());
    fake_expect_key(0, AKA_EVENT_KEY, AKA_KEY_ENC, AKA_KEY_ROTATE);
    TEST_ASSERT_EQUAL_INT(-1, fake_event(0).payload.key.value);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_20_clean_steps_each_way);
    RUN_TEST(test_bounce_adds_no_step);
    RUN_TEST(test_bounce_on_one_pin_at_rest_is_no_step);
    RUN_TEST(test_turning_half_way_and_back_is_no_step);
    RUN_TEST(test_one_missed_transition_keeps_the_step);
    RUN_TEST(test_30_steps_a_second_loses_nothing);
    RUN_TEST(test_acceleration_follows_the_speed);
    RUN_TEST(test_first_step_and_a_reversal_are_not_accelerated);
    RUN_TEST(test_engine_posts_rotation_events);
    return UNITY_END();
}
