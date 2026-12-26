// ReplayGain: the choice of gain and applying it.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "aka_dsp_rg.h"
#include "unity.h"

#define FRAMES 4800
#define FULL 2147483648.0

static int32_t in[FRAMES * 2];
static int32_t out[FRAMES * 2];

void setUp(void) {}
void tearDown(void) {}

static aka_tags_gain_t tag(float gain_db, float peak)
{
    return (aka_tags_gain_t){.gain_db = gain_db, .peak = peak, .has_gain = true,
                             .has_peak = true};
}

// A square wave at `level` of full scale.
static void fill(double level)
{
    for (size_t i = 0; i < FRAMES * 2; i++) {
        in[i] = (int32_t)((i / 2 % 2 == 0 ? level : -level) * (FULL - 1.0));
    }
}

static double output_peak(void)
{
    double peak = 0.0;
    for (size_t i = 0; i < FRAMES * 2; i++) {
        peak = fmax(peak, fabs((double)out[i] / FULL));
    }
    return peak;
}

static void apply(float factor, int bits)
{
    aka_dsp_gain_t gain;
    aka_dsp_gain_init(&gain);
    aka_dsp_gain_set(&gain, factor, 0);
    aka_dsp_gain_apply(&gain, in, out, FRAMES, bits);
}

static void test_negative_gain_is_applied(void)
{
    const aka_tags_gain_t track = tag(-8.0f, 0.5f);
    const aka_dsp_rg_t rg = aka_dsp_rg_gain(AKA_DSP_RG_TRACK, 0.0f, &track, NULL);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -8.0f, rg.db);
    TEST_ASSERT_FALSE(rg.limited);
    fill(0.5);
    apply(rg.gain, 32);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.5 * pow(10.0, -8.0 / 20.0), output_peak());
}

static void test_gain_that_would_clip_is_reduced(void)
{
    const aka_tags_gain_t track = tag(6.0f, 0.9f);
    const aka_dsp_rg_t rg = aka_dsp_rg_gain(AKA_DSP_RG_TRACK, 2.0f, &track, NULL);
    TEST_ASSERT_TRUE(rg.limited);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 1.0f / 0.9f, rg.gain);
    fill(0.9);
    apply(rg.gain, 32);
    TEST_ASSERT_TRUE(output_peak() <= 1.0);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 1.0, output_peak());
}

static void test_preamp_is_added(void)
{
    const aka_tags_gain_t track = tag(-8.0f, 0.5f);
    const aka_dsp_rg_t rg = aka_dsp_rg_gain(AKA_DSP_RG_TRACK, 2.0f, &track, NULL);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -6.0f, rg.db);
}

static void test_album_mode_prefers_the_album_and_falls_back(void)
{
    const aka_tags_gain_t track = tag(-3.0f, 0.5f);
    const aka_tags_gain_t album = tag(-5.0f, 0.5f);
    const aka_tags_gain_t none = {0};
    aka_dsp_rg_t rg = aka_dsp_rg_gain(AKA_DSP_RG_ALBUM, 0.0f, &track, &album);
    TEST_ASSERT_EQUAL_INT(AKA_DSP_RG_FROM_ALBUM, rg.source);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -5.0f, rg.db);
    rg = aka_dsp_rg_gain(AKA_DSP_RG_ALBUM, 0.0f, &track, &none);
    TEST_ASSERT_EQUAL_INT(AKA_DSP_RG_FROM_TRACK, rg.source);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -3.0f, rg.db);
}

// E-9
static void test_no_tag_is_zero_db(void)
{
    const aka_tags_gain_t none = {0};
    const aka_dsp_rg_t rg = aka_dsp_rg_gain(AKA_DSP_RG_TRACK, 6.0f, &none, &none);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, rg.gain);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, rg.db);
    TEST_ASSERT_EQUAL_INT(AKA_DSP_RG_FROM_NONE, rg.source);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, aka_dsp_rg_gain(AKA_DSP_RG_TRACK, 6.0f, NULL, NULL).gain);
}

static void test_malformed_tags_count_as_none(void)
{
    const float bad[] = {NAN, INFINITY, -INFINITY, 90.0f, -90.0f};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        const aka_tags_gain_t track = tag(bad[i], 0.5f);
        TEST_ASSERT_EQUAL_FLOAT(
            1.0f, aka_dsp_rg_gain(AKA_DSP_RG_TRACK, 0.0f, &track, NULL).gain);
    }
}

static void test_no_boost_without_a_usable_peak(void)
{
    const float peaks[] = {0.0f, -1.0f, NAN, 1000.0f};
    for (size_t i = 0; i < sizeof(peaks) / sizeof(peaks[0]); i++) {
        const aka_tags_gain_t track = tag(9.0f, peaks[i]);
        const aka_dsp_rg_t rg = aka_dsp_rg_gain(AKA_DSP_RG_TRACK, 0.0f, &track, NULL);
        TEST_ASSERT_TRUE(rg.limited);
        TEST_ASSERT_EQUAL_FLOAT(1.0f, rg.gain);
    }
}

static void test_off_ignores_the_tags(void)
{
    const aka_tags_gain_t track = tag(-8.0f, 0.5f);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, aka_dsp_rg_gain(AKA_DSP_RG_OFF, 6.0f, &track, &track).gain);
}

static void test_unity_gain_copies_every_bit(void)
{
    for (size_t i = 0; i < FRAMES * 2; i++) {
        in[i] = (int32_t)(i * 2654435761u);
    }
    apply(1.0f, 16);
    TEST_ASSERT_EQUAL_MEMORY(in, out, sizeof(in));
}

static void test_output_keeps_the_bit_depth(void)
{
    fill(0.3);
    apply(0.5f, 16);
    for (size_t i = 0; i < FRAMES * 2; i++) {
        TEST_ASSERT_EQUAL_INT32(0, out[i] & 0xFFFF);
        TEST_ASSERT_INT_WITHIN(2 << 16, in[i] / 2, out[i]); // dither: within two steps
    }
}

static void test_a_new_gain_ramps(void)
{
    fill(0.5);
    for (size_t i = 0; i < FRAMES * 2; i++) {
        in[i] = 1 << 30;
    }
    aka_dsp_gain_t gain;
    aka_dsp_gain_init(&gain);
    aka_dsp_gain_set(&gain, 0.5f, 480);
    aka_dsp_gain_apply(&gain, in, out, FRAMES, 32);
    int32_t last = in[0];
    for (size_t i = 0; i < FRAMES; i++) {
        TEST_ASSERT_TRUE(out[2 * i] <= last);
        TEST_ASSERT_TRUE(last - out[2 * i] < 1200000); // half of 2^30 in 480 steps
        last = out[2 * i];
    }
    TEST_ASSERT_EQUAL_INT32(1 << 29, out[FRAMES * 2 - 1]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_negative_gain_is_applied);
    RUN_TEST(test_gain_that_would_clip_is_reduced);
    RUN_TEST(test_preamp_is_added);
    RUN_TEST(test_album_mode_prefers_the_album_and_falls_back);
    RUN_TEST(test_no_tag_is_zero_db);
    RUN_TEST(test_malformed_tags_count_as_none);
    RUN_TEST(test_no_boost_without_a_usable_peak);
    RUN_TEST(test_off_ignores_the_tags);
    RUN_TEST(test_unity_gain_copies_every_bit);
    RUN_TEST(test_output_keeps_the_bit_depth);
    RUN_TEST(test_a_new_gain_ramps);
    return UNITY_END();
}
