// Ladder voltages to keys: noise, a single-sample spike and chords.
#include "fake_port.h"
#include "unity.h"

#define NOISE 30 // permille

typedef struct {
    int permille;
    uint8_t mask;
} level_t;

// none, second key, first key, both.
static const level_t LEVELS[] = {{1000, 0}, {640, 2}, {520, 1}, {410, 3}};
#define LEVEL_COUNT (sizeof(LEVELS) / sizeof(LEVELS[0]))

void setUp(void)
{
    fake_reset();
    fake_run(50);
}

void tearDown(void) {}

static void test_every_noisy_level_decodes(void)
{
    for (size_t i = 0; i < LEVEL_COUNT; i++) {
        for (int noise = -NOISE; noise <= NOISE; noise++) {
            TEST_ASSERT_EQUAL_UINT8(LEVELS[i].mask,
                                    aka_input_ladder_decode(LEVELS[i].permille + noise));
        }
    }
}

static void test_thresholds(void)
{
    TEST_ASSERT_EQUAL_UINT8(3, aka_input_ladder_decode(459));
    TEST_ASSERT_EQUAL_UINT8(1, aka_input_ladder_decode(460));
    TEST_ASSERT_EQUAL_UINT8(1, aka_input_ladder_decode(579));
    TEST_ASSERT_EQUAL_UINT8(2, aka_input_ladder_decode(580));
    TEST_ASSERT_EQUAL_UINT8(2, aka_input_ladder_decode(819));
    TEST_ASSERT_EQUAL_UINT8(0, aka_input_ladder_decode(820));
}

static void run_noisy(int ladder, int permille, uint32_t duration_ms)
{
    for (uint32_t i = 0; i < duration_ms / AKA_INPUT_SAMPLE_MS; i++) {
        fake.ladder[ladder] = permille + (i % 2 == 0 ? NOISE : -NOISE);
        fake_run(AKA_INPUT_SAMPLE_MS);
    }
}

static void test_noisy_levels_press_the_right_keys(void)
{
    static const aka_key_id_t KEYS[AKA_INPUT_LADDERS][2] = {
        {AKA_KEY_MX1, AKA_KEY_MX4}, // SW1 bottom left, SW2 bottom right
        {AKA_KEY_MX2, AKA_KEY_MX3}, // SW3 top left, SW4 top right
    };
    for (int ladder = 0; ladder < AKA_INPUT_LADDERS; ladder++) {
        for (int key = 0; key < 2; key++) {
            setUp();
            run_noisy(ladder, key == 0 ? 520 : 640, 100);
            TEST_ASSERT_EQUAL_INT(1, fake_event_count());
            fake_expect_key(0, AKA_EVENT_KEY, KEYS[ladder][key], AKA_KEY_PRESS);
        }
    }
}

static void test_a_single_sample_spike_is_nothing(void)
{
    for (size_t i = 1; i < LEVEL_COUNT; i++) {
        fake.ladder[0] = LEVELS[i].permille;
        fake_run(AKA_INPUT_SAMPLE_MS);
        fake.ladder[0] = FAKE_RELEASED;
        fake_run(50);
    }
    TEST_ASSERT_EQUAL_INT(0, fake_event_count());
}

static void test_both_keys_of_a_ladder_are_delivered(void)
{
    run_noisy(0, 410, 100);

    TEST_ASSERT_EQUAL_INT(2, fake_event_count());
    fake_expect_key(0, AKA_EVENT_KEY, AKA_KEY_MX1, AKA_KEY_PRESS);
    fake_expect_key(1, AKA_EVENT_KEY, AKA_KEY_MX4, AKA_KEY_PRESS);

    fake_clear_events();
    fake.ladder[0] = FAKE_RELEASED;
    fake_run(50);
    TEST_ASSERT_EQUAL_INT(2, fake_event_count());
    fake_expect_key(0, AKA_EVENT_KEY, AKA_KEY_MX1, AKA_KEY_RELEASE);
    fake_expect_key(1, AKA_EVENT_KEY, AKA_KEY_MX4, AKA_KEY_RELEASE);
}

static void test_a_second_key_joins_and_leaves(void)
{
    run_noisy(1, 520, 100); // MX2
    run_noisy(1, 410, 100); // MX3 too
    run_noisy(1, 640, 100); // MX2 let go

    TEST_ASSERT_EQUAL_INT(3, fake_event_count());
    fake_expect_key(0, AKA_EVENT_KEY, AKA_KEY_MX2, AKA_KEY_PRESS);
    fake_expect_key(1, AKA_EVENT_KEY, AKA_KEY_MX3, AKA_KEY_PRESS);
    fake_expect_key(2, AKA_EVENT_KEY, AKA_KEY_MX2, AKA_KEY_RELEASE);
}

static void test_a_failed_read_changes_nothing(void)
{
    run_noisy(0, 520, 100);
    fake_clear_events();
    fake.ladder_result = ESP_ERR_TIMEOUT;
    fake_run(100);

    TEST_ASSERT_EQUAL_INT(0, fake_event_count());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_every_noisy_level_decodes);
    RUN_TEST(test_thresholds);
    RUN_TEST(test_noisy_levels_press_the_right_keys);
    RUN_TEST(test_a_single_sample_spike_is_nothing);
    RUN_TEST(test_both_keys_of_a_ladder_are_delivered);
    RUN_TEST(test_a_second_key_joins_and_leaves);
    RUN_TEST(test_a_failed_read_changes_nothing);
    return UNITY_END();
}
