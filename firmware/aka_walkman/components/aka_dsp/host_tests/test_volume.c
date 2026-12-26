// The volume curve.
#include "aka_dsp.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_ends_and_default(void)
{
    TEST_ASSERT_EQUAL_FLOAT(-80.0f, aka_dsp_volume_db(0));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, aka_dsp_volume_db(100));
    TEST_ASSERT_EQUAL_FLOAT(-30.0f, aka_dsp_volume_db(AKA_DSP_VOLUME_DEFAULT));
}

static void test_monotonic_with_limited_steps(void)
{
    for (int n = 0; n < 100; n++) {
        const float step = aka_dsp_volume_db(n + 1) - aka_dsp_volume_db(n);
        TEST_ASSERT_TRUE(step > 0.0f);
        TEST_ASSERT_TRUE(n < 80 || step <= 1.0f);
        TEST_ASSERT_TRUE(n >= 20 || step <= 3.0f);
    }
}

static void test_out_of_range_is_the_nearest_end(void)
{
    TEST_ASSERT_EQUAL_FLOAT(-80.0f, aka_dsp_volume_db(-5));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, aka_dsp_volume_db(500));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_ends_and_default);
    RUN_TEST(test_monotonic_with_limited_steps);
    RUN_TEST(test_out_of_range_is_the_nearest_end);
    return UNITY_END();
}
