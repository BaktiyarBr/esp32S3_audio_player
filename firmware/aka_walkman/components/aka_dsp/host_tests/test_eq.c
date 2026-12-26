// The equaliser: response, bypass, ramps and output format.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "aka_dsp_eq.h"
#include "unity.h"

#define FRAMES_MAX 192000
#define AMPLITUDE (1 << 28) // -18 dBFS: room for a boost
#define PI 3.14159265358979323846
#define BLOCK 480

static int32_t audio[FRAMES_MAX * 2];
static aka_dsp_eq_t eq;

void setUp(void)
{
    aka_dsp_eq_init(&eq);
}

void tearDown(void) {}

static void fill_sine(double hz, uint32_t rate)
{
    for (size_t i = 0; i < rate; i++) {
        const int32_t sample = (int32_t)(AMPLITUDE * sin(2.0 * PI * hz * (double)i / rate));
        audio[2 * i] = sample;
        audio[2 * i + 1] = -sample;
    }
}

static void process(size_t frames, int bits)
{
    for (size_t at = 0; at < frames; at += BLOCK) {
        const size_t n = frames - at < BLOCK ? frames - at : BLOCK;
        aka_dsp_eq_process(&eq, &audio[2 * at], n, bits);
    }
}

// Level change in dB of one channel over the second half of a second of sine.
static double response_db(double hz, uint32_t rate, int channel)
{
    fill_sine(hz, rate);
    process(rate, 32);
    double sum = 0.0;
    for (size_t i = rate / 2; i < rate; i++) {
        sum += (double)audio[2 * i + channel] * (double)audio[2 * i + channel];
    }
    const double rms = sqrt(sum / (double)(rate - rate / 2));
    return 20.0 * log10(rms / (AMPLITUDE / sqrt(2.0)));
}

// Ten bands, flat but for one.
static void one_band(aka_dsp_coef_t coefs[AKA_DSP_BANDS], size_t index, float hz,
                     float gain_db, float q, uint32_t rate)
{
    aka_dsp_band_t bands[AKA_DSP_BANDS];
    aka_dsp_eq_preset_bands(AKA_DSP_PRESET_FLAT, bands);
    bands[index] = (aka_dsp_band_t){.hz = hz, .gain_db = gain_db, .q = q};
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        coefs[i] = aka_dsp_eq_design(&bands[i], rate);
    }
}

static double single(double hz, float centre, float gain_db, uint32_t rate)
{
    aka_dsp_coef_t coefs[AKA_DSP_BANDS];
    one_band(coefs, 5, centre, gain_db, 1.0f, rate);
    aka_dsp_eq_init(&eq);
    aka_dsp_eq_set(&eq, coefs, 0);
    return response_db(hz, rate, 0);
}

// E-4
static void test_peak_at_1k(void)
{
    TEST_ASSERT_FLOAT_WITHIN(0.2f, 6.0, single(1000.0, 1000.0f, 6.0f, 44100));
    TEST_ASSERT_FLOAT_WITHIN(0.5f, 0.0, single(100.0, 1000.0f, 6.0f, 44100));
}

// E-6
static void test_same_gain_at_the_centre_for_two_rates(void)
{
    const double low = single(1000.0, 1000.0f, 6.0f, 44100);
    const double high = single(1000.0, 1000.0f, 6.0f, 96000);
    TEST_ASSERT_FLOAT_WITHIN(0.1f, low, high);
}

static void test_every_band_at_every_rate(void)
{
    const uint32_t rates[] = {44100, 48000, 88200, 96000, 176400, 192000};
    aka_dsp_band_t bands[AKA_DSP_BANDS];
    aka_dsp_eq_preset_bands(AKA_DSP_PRESET_FLAT, bands);
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); r++) {
        TEST_ASSERT_TRUE(aka_dsp_eq_rate_supported(rates[r]));
        for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
            const float gain = i % 2 == 0 ? 12.0f : -12.0f;
            TEST_ASSERT_FLOAT_WITHIN(
                0.2f, gain, single(bands[i].hz, bands[i].hz, gain, rates[r]));
        }
    }
    TEST_ASSERT_FALSE(aka_dsp_eq_rate_supported(352800));
    TEST_ASSERT_FALSE(aka_dsp_eq_rate_supported(0));
}

static void test_both_channels(void)
{
    aka_dsp_coef_t coefs[AKA_DSP_BANDS];
    one_band(coefs, 5, 1000.0f, 6.0f, 1.0f, 48000);
    aka_dsp_eq_set(&eq, coefs, 0);
    TEST_ASSERT_FLOAT_WITHIN(0.2f, 6.0, response_db(1000.0, 48000, 1));
}

static void test_presets(void)
{
    aka_dsp_band_t bands[AKA_DSP_BANDS];
    aka_dsp_eq_preset_bands(AKA_DSP_PRESET_FLAT, bands);
    TEST_ASSERT_TRUE(aka_dsp_eq_flat(bands));
    const aka_dsp_preset_t others[] = {AKA_DSP_PRESET_WARM, AKA_DSP_PRESET_BASS,
                                       AKA_DSP_PRESET_VOCAL};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        aka_dsp_eq_preset_bands(others[i], bands);
        TEST_ASSERT_FALSE(aka_dsp_eq_flat(bands));
    }
    aka_dsp_eq_preset_bands(AKA_DSP_PRESET_WARM, bands);
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) { // all ten are at work
        TEST_ASSERT_TRUE(bands[i].gain_db != 0.0f);
    }
}

static void test_not_running_leaves_every_bit(void)
{
    for (size_t i = 0; i < 2000; i++) {
        audio[i] = (int32_t)(i * 2654435761u);
    }
    static int32_t before[2000];
    memcpy(before, audio, sizeof(before));
    process(1000, 16);
    aka_dsp_eq_set(&eq, NULL, 480);
    process(1000, 16);
    TEST_ASSERT_EQUAL_MEMORY(before, audio, sizeof(before));
}

static void test_switching_off_ends_bit_exact(void)
{
    aka_dsp_coef_t coefs[AKA_DSP_BANDS];
    one_band(coefs, 5, 1000.0f, 6.0f, 1.0f, 48000);
    aka_dsp_eq_set(&eq, coefs, 0);
    fill_sine(1000.0, 48000);
    process(4800, 16);
    aka_dsp_eq_set(&eq, NULL, 480);
    fill_sine(1000.0, 48000);
    process(4800, 16); // the ramp
    TEST_ASSERT_FALSE(eq.running);
    static int32_t before[2000];
    fill_sine(333.0, 48000);
    memcpy(before, audio, sizeof(before));
    process(1000, 16);
    TEST_ASSERT_EQUAL_MEMORY(before, audio, sizeof(before));
}

// The largest step from one sample to the next on the left.
static double largest_step(size_t frames)
{
    double step = 0.0;
    for (size_t i = 1; i < frames; i++) {
        step = fmax(step, fabs((double)audio[2 * i] - (double)audio[2 * (i - 1)]));
    }
    return step;
}

// A cosine, so that each change comes at a peak of the signal, where a switch
// that does not ramp is heard most.
static void fill_cosine_100(void)
{
    for (size_t i = 0; i < 48000; i++) {
        audio[2 * i] = (int32_t)(AMPLITUDE * cos(2.0 * PI * 100.0 * (double)i / 48000.0));
        audio[2 * i + 1] = audio[2 * i];
    }
}

// The steepest the 100 Hz signal gets at +12 dB, with room for the ramp itself.
#define CLEAN_STEP (AMPLITUDE * 4.0 * 2.0 * PI * 100.0 / 48000.0 * 2.0)

static void test_changes_do_not_click(void)
{
    aka_dsp_coef_t boost[AKA_DSP_BANDS];
    aka_dsp_coef_t cut[AKA_DSP_BANDS];
    one_band(boost, 2, 100.0f, 12.0f, 1.0f, 48000);
    one_band(cut, 2, 100.0f, -12.0f, 1.0f, 48000);
    const aka_dsp_coef_t *changes[] = {boost, cut, boost, NULL};
    int32_t last = AMPLITUDE;
    for (size_t c = 0; c < sizeof(changes) / sizeof(changes[0]); c++) {
        fill_cosine_100();
        aka_dsp_eq_set(&eq, changes[c], 480);
        process(9600, 32); // 20 whole periods
        TEST_ASSERT_TRUE(fabs((double)audio[0] - last) < CLEAN_STEP);
        TEST_ASSERT_TRUE(largest_step(9600) < CLEAN_STEP);
        last = audio[2 * 9599];
    }
}

// The same test sees a change without a ramp.
static void test_a_change_without_a_ramp_would_click(void)
{
    aka_dsp_coef_t boost[AKA_DSP_BANDS];
    one_band(boost, 2, 100.0f, 12.0f, 1.0f, 48000);
    aka_dsp_eq_set(&eq, boost, 0);
    fill_cosine_100();
    process(9600, 32);
    const int32_t last = audio[2 * 9599];
    aka_dsp_eq_set(&eq, NULL, 0);
    fill_cosine_100();
    process(480, 32);
    TEST_ASSERT_TRUE(fabs((double)audio[0] - last) > CLEAN_STEP);
}

static void test_dither_only_below_32_bits(void)
{
    aka_dsp_coef_t coefs[AKA_DSP_BANDS];
    one_band(coefs, 5, 1000.0f, 3.0f, 1.0f, 48000);
    const int depths[] = {16, 24};
    for (size_t d = 0; d < 2; d++) {
        aka_dsp_eq_init(&eq);
        aka_dsp_eq_set(&eq, coefs, 0);
        fill_sine(1000.0, 48000);
        process(4800, depths[d]);
        for (size_t i = 0; i < 9600; i++) {
            TEST_ASSERT_EQUAL_INT32(0, audio[i] & (int32_t)((1u << (32 - depths[d])) - 1u));
        }
    }
}

static void test_boost_of_full_scale_clips_without_wrapping(void)
{
    aka_dsp_coef_t coefs[AKA_DSP_BANDS];
    one_band(coefs, 5, 1000.0f, 12.0f, 1.0f, 48000);
    const int depths[] = {16, 32};
    for (size_t d = 0; d < 2; d++) {
        aka_dsp_eq_init(&eq);
        aka_dsp_eq_set(&eq, coefs, 0);
        fill_sine(1000.0, 48000);
        for (size_t i = 0; i < 9600; i++) {
            audio[i] *= 7; // close to full scale
        }
        process(4800, depths[d]);
        int32_t top = 0;
        for (size_t i = 1; i < 4800; i++) {
            const int64_t step = (int64_t)audio[2 * i] - audio[2 * i - 2];
            TEST_ASSERT_TRUE(llabs(step) < (int64_t)INT32_MAX); // a wrap would jump
            top = audio[2 * i] > top ? audio[2 * i] : top;
        }
        TEST_ASSERT_TRUE(top > INT32_MAX - (1 << 17));
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_peak_at_1k);
    RUN_TEST(test_same_gain_at_the_centre_for_two_rates);
    RUN_TEST(test_every_band_at_every_rate);
    RUN_TEST(test_both_channels);
    RUN_TEST(test_presets);
    RUN_TEST(test_not_running_leaves_every_bit);
    RUN_TEST(test_switching_off_ends_bit_exact);
    RUN_TEST(test_changes_do_not_click);
    RUN_TEST(test_a_change_without_a_ramp_would_click);
    RUN_TEST(test_dither_only_below_32_bits);
    RUN_TEST(test_boost_of_full_scale_clips_without_wrapping);
    return UNITY_END();
}
