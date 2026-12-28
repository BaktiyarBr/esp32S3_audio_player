// The time stretcher (E-3): output length, pitch, loudness and cost.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "spk_stretch.h"
#include "unity.h"

#define CHUNK 4096
#define SECONDS 4
#define TONE_HZ 1000.0
#define AMPLITUDE 0x30000000
#define PI 3.14159265358979323846
// What a multiply-accumulate pair of the search, with its two loads, is taken
// to cost on the S3, with some room. The board check measures the real share.
#define CYCLES_PER_MAC 14
// And the copy and cross-fade of one output frame.
#define CYCLES_PER_FRAME 60
#define CPU_HZ 240000000.0
#define BUDGET 0.35

static int32_t held[2 * SPK_STRETCH_IN_FRAMES];
static int32_t *out;
static size_t out_frames;
static uint64_t macs;

void setUp(void) {}

void tearDown(void)
{
    free(out);
    out = NULL;
}

// A tone of SECONDS through the stretcher, in the chunks of the player.
static void stretch(uint32_t rate, float speed, int bits)
{
    const size_t total = (size_t)rate * SECONDS;
    const size_t room = total * 2 + 3 * CHUNK;
    out = malloc(room * 2 * sizeof(*out));
    int32_t *in = malloc(CHUNK * 2 * sizeof(*in));
    static spk_stretch_t s;
    spk_stretch_init(&s, held, rate, speed, bits);
    out_frames = 0;
    for (size_t at = 0; at < total; at += CHUNK) {
        const size_t n = total - at < CHUNK ? total - at : CHUNK;
        for (size_t i = 0; i < n; i++) {
            const int32_t v =
                (int32_t)(AMPLITUDE * sin(2 * PI * TONE_HZ * (double)(at + i) / rate));
            in[2 * i] = v;
            in[2 * i + 1] = -v;
        }
        out_frames += spk_stretch_process(&s, in, n, out + 2 * out_frames, 3 * CHUNK);
    }
    macs = s.macs;
    out_frames += spk_stretch_flush(&s, out + 2 * out_frames, 3 * CHUNK);
    free(in);
}

// Power of one frequency in the left channel (Goertzel over a window).
static double power(uint32_t rate, double hz, size_t from, size_t n)
{
    double re = 0, im = 0;
    for (size_t i = 0; i < n; i++) {
        const double w = 0.5 - 0.5 * cos(2 * PI * (double)i / (double)n); // Hann
        const double v = w * (double)out[2 * (from + i)];
        re += v * cos(2 * PI * hz * (double)i / rate);
        im += v * sin(2 * PI * hz * (double)i / rate);
    }
    return re * re + im * im;
}

// The strongest frequency between 900 and 1100 Hz, to 2 Hz. That the energy is
// there and nowhere else is checked below.
static double peak_hz(uint32_t rate)
{
    const size_t n = rate / 2; // half a second from the middle
    const size_t from = (out_frames - n) / 2;
    double best = 0, at = 0;
    for (double hz = 900; hz <= 1100; hz += 2) {
        const double p = power(rate, hz, from, n);
        if (p > best) {
            best = p;
            at = hz;
        }
    }
    return at;
}

static void check(uint32_t rate, float speed)
{
    stretch(rate, speed, 16);
    const double ratio = (double)out_frames / ((double)rate * SECONDS);
    TEST_ASSERT_FLOAT_WITHIN(0.01f / speed, 1.0f / speed, (float)ratio);
    TEST_ASSERT_FLOAT_WITHIN((float)(0.02 * TONE_HZ), (float)TONE_HZ, (float)peak_hz(rate));
    for (size_t i = 0; i < 2 * out_frames; i++) {
        TEST_ASSERT_TRUE(out[i] <= AMPLITUDE && out[i] >= -AMPLITUDE - 0x10000);
        TEST_ASSERT_EQUAL_INT32(0, out[i] & 0xffff); // whole 16-bit steps
    }
}

static void test_48k_at_0_75(void)
{
    check(48000, 0.75f);
}
static void test_48k_at_1_25(void)
{
    check(48000, 1.25f);
}
static void test_48k_at_1_5(void)
{
    check(48000, 1.5f);
}
static void test_48k_at_2_0(void)
{
    check(48000, 2.0f);
}
static void test_44k1_at_0_75(void)
{
    check(44100, 0.75f);
}
static void test_44k1_at_1_5(void)
{
    check(44100, 1.5f);
}
static void test_44k1_at_1_75(void)
{
    check(44100, 1.75f);
}
static void test_44k1_at_2_0(void)
{
    check(44100, 2.0f);
}

// Most of the energy stays at the tone: no warble from bad joins.
static void test_the_tone_stays_clean(void)
{
    stretch(48000, 1.5f, 32);
    const size_t n = 48000;
    const size_t from = (out_frames - n) / 2;
    double energy = 0;
    double windowed = 0;
    for (size_t i = 0; i < n; i++) {
        const double w = 0.5 - 0.5 * cos(2 * PI * (double)i / (double)n);
        const double v = w * (double)out[2 * (from + i)];
        energy += v * v;
        windowed += w * w;
    }
    double near = 0;
    for (double hz = TONE_HZ - 3; hz <= TONE_HZ + 3; hz += 1) {
        near += power(48000, hz, from, n);
    }
    // Parseval over 1 Hz bins; the two sides of the spectrum.
    TEST_ASSERT_TRUE(2 * near / (double)n > 0.9 * energy);
    TEST_ASSERT_TRUE(windowed > 0);
}

static void test_cost_at_2x_48k_is_within_35_percent_of_a_core(void)
{
    stretch(48000, 2.0f, 16);
    const double cycles = (double)macs / 2 * CYCLES_PER_MAC + (double)out_frames * CYCLES_PER_FRAME;
    const double audio_s = (double)out_frames / 48000;
    const double share = cycles / audio_s / CPU_HZ;
    printf("stretch: cycles_per_s=%.0f share=%.1f%%\n", cycles / audio_s, 100 * share);
    TEST_ASSERT_TRUE(share < BUDGET);
}

static void test_silence_stays_silent_and_a_short_file_comes_out(void)
{
    static int32_t in[2 * 600];
    static int32_t made[2 * 4096];
    static spk_stretch_t s;
    spk_stretch_init(&s, held, 48000, 2.0f, 16);
    TEST_ASSERT_EQUAL_UINT32(0, spk_stretch_process(&s, in, 600, made, 4096));
    const size_t n = spk_stretch_flush(&s, made, 4096);
    TEST_ASSERT_EQUAL_UINT32(300, n);
    for (size_t i = 0; i < 2 * n; i++) {
        TEST_ASSERT_EQUAL_INT32(0, made[i]);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_48k_at_0_75);
    RUN_TEST(test_48k_at_1_25);
    RUN_TEST(test_48k_at_1_5);
    RUN_TEST(test_48k_at_2_0);
    RUN_TEST(test_44k1_at_0_75);
    RUN_TEST(test_44k1_at_1_5);
    RUN_TEST(test_44k1_at_1_75);
    RUN_TEST(test_44k1_at_2_0);
    RUN_TEST(test_the_tone_stays_clean);
    RUN_TEST(test_cost_at_2x_48k_is_within_35_percent_of_a_core);
    RUN_TEST(test_silence_stays_silent_and_a_short_file_comes_out);
    return UNITY_END();
}
