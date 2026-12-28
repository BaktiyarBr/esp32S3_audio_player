// The code's matcher. Keys are written as letters: + and - are knob notches,
// L R B are MX2 MX3 MX1, A is the knob push; S and M are SRC and MX4.
#include "aka_konami.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static aka_event_key_t key_of(char letter)
{
    switch (letter) {
    case '+':
        return (aka_event_key_t){.key = AKA_KEY_ENC, .action = AKA_KEY_ROTATE, .value = 1};
    case '-': // an accelerated notch is still one notch
        return (aka_event_key_t){.key = AKA_KEY_ENC, .action = AKA_KEY_ROTATE, .value = -4};
    case 'L':
        return (aka_event_key_t){.key = AKA_KEY_MX2, .action = AKA_KEY_PRESS};
    case 'R':
        return (aka_event_key_t){.key = AKA_KEY_MX3, .action = AKA_KEY_PRESS};
    case 'B':
        return (aka_event_key_t){.key = AKA_KEY_MX1, .action = AKA_KEY_PRESS};
    case 'S':
        return (aka_event_key_t){.key = AKA_KEY_SRC, .action = AKA_KEY_PRESS};
    case 'M':
        return (aka_event_key_t){.key = AKA_KEY_MX4, .action = AKA_KEY_PRESS};
    default:
        return (aka_event_key_t){.key = AKA_KEY_ENC, .action = AKA_KEY_PUSH};
    }
}

static bool opens(const char *keys)
{
    aka_konami_t state = {0};
    for (const char *letter = keys; *letter != '\0'; letter++) {
        const aka_event_key_t key = key_of(*letter);
        state = aka_konami_key(state, &key);
        const aka_event_key_t release = {.key = key.key, .action = AKA_KEY_RELEASE};
        state = aka_konami_key(state, &release);
    }
    return aka_konami_done(state);
}

static void test_the_code_opens_in_either_knob_direction(void)
{
    TEST_ASSERT_TRUE(opens("++--LRLRBA"));
    TEST_ASSERT_TRUE(opens("--++LRLRBA"));
}

static void test_wrong_or_short_codes_do_not_open(void)
{
    TEST_ASSERT_FALSE(opens("++--LRLRB"));
    TEST_ASSERT_FALSE(opens("++--LRLRAB"));
    TEST_ASSERT_FALSE(opens("+-LRLRBA"));
    TEST_ASSERT_FALSE(opens("++--LLRRBA"));
    TEST_ASSERT_FALSE(opens("LRLRBA"));
}

static void test_a_notch_too_far_is_forgiven(void)
{
    TEST_ASSERT_TRUE(opens("+++---LRLRBA"));
}

static void test_a_mistake_starts_over(void)
{
    TEST_ASSERT_TRUE(opens("++--LRR++--LRLRBA"));
    TEST_ASSERT_TRUE(opens("-++--LRLRBA"));
    TEST_ASSERT_TRUE(opens("++-++--LRLRBA"));
    TEST_ASSERT_FALSE(opens("++--LRSLRBA"));
    TEST_ASSERT_FALSE(opens("++--LRLRBMA"));
    TEST_ASSERT_TRUE(opens("++S++--LRLRBA"));
    TEST_ASSERT_TRUE(opens("--++--LRLRBA"));
    TEST_ASSERT_TRUE(opens("++--++LRLRBA"));
    TEST_ASSERT_TRUE(opens("--+++--LRLRBA"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_code_opens_in_either_knob_direction);
    RUN_TEST(test_wrong_or_short_codes_do_not_open);
    RUN_TEST(test_a_notch_too_far_is_forgiven);
    RUN_TEST(test_a_mistake_starts_over);
    return UNITY_END();
}
