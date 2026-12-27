// E-7: a 1 kHz sine at 44.1 kHz comes out at 48 kHz as a 1 kHz sine, with noise
// and distortion below -80 dB.
#include <math.h>
#include <stdint.h>

#include "aka_ap_resample.h"
#include "unity.h"

#define IN_RATE 44100
#define OUT_RATE 48000
#define SECONDS 2
#define IN_FRAMES (IN_RATE * SECONDS)
#define OUT_MAX (OUT_RATE * SECONDS + 1024)
#define SETTLE 2048 // the filter fills
#define LEFT_HZ 1000.0
#define RIGHT_HZ 6000.0
#define PERIOD_FRAMES 48u // of LEFT_HZ at OUT_RATE; six of RIGHT_HZ
#define AMPLITUDE 16384.0 // -6 dBFS
#define TAU 6.28318530717958647692

static int16_t in[IN_FRAMES * 2];
static int32_t out[OUT_MAX * 2];
static aka_ap_resample_t *resample;

void setUp(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_ap_resample_create(&resample));
}

void tearDown(void)
{
    aka_ap_resample_destroy(resample);
    resample = NULL;
}

static size_t convert(void)
{
    for (int i = 0; i < IN_FRAMES; i++) {
        in[i * 2] = (int16_t)lround(AMPLITUDE * sin(TAU * LEFT_HZ * i / IN_RATE));
        in[i * 2 + 1] = (int16_t)lround(AMPLITUDE * sin(TAU * RIGHT_HZ * i / IN_RATE));
    }
    size_t made = 0;
    for (int done = 0; done < IN_FRAMES;) {
        const int left = IN_FRAMES - done;
        const int chunk = left < AKA_AP_RESAMPLE_IN_MAX ? left : AKA_AP_RESAMPLE_IN_MAX;
        TEST_ASSERT_TRUE(made + AKA_AP_RESAMPLE_OUT_MAX <= OUT_MAX);
        made += aka_ap_resample_run(resample, in + done * 2, (size_t)chunk, out + made * 2);
        done += chunk;
    }
    return made;
}

// Everything that is not the best-fitting sine of `hz` (and DC), in dB below it.
static double thd_n_db(int channel, double hz, size_t frames, double *amplitude)
{
    const size_t from = SETTLE;
    // A whole number of periods of both tones, so that sine, cosine and DC are
    // independent of one another.
    const size_t to = from + (frames - 2 * SETTLE) / PERIOD_FRAMES * PERIOD_FRAMES;
    double s = 0.0;
    double c = 0.0;
    double dc = 0.0;
    for (size_t i = from; i < to; i++) {
        const double value = out[i * 2 + channel] / 2147483648.0;
        s += value * sin(TAU * hz * i / OUT_RATE);
        c += value * cos(TAU * hz * i / OUT_RATE);
        dc += value;
    }
    const double n = (double)(to - from);
    s *= 2.0 / n;
    c *= 2.0 / n;
    dc /= n;
    double rest = 0.0;
    for (size_t i = from; i < to; i++) {
        const double value = out[i * 2 + channel] / 2147483648.0;
        const double fit = dc + s * sin(TAU * hz * i / OUT_RATE)
                           + c * cos(TAU * hz * i / OUT_RATE);
        rest += (value - fit) * (value - fit);
    }
    *amplitude = sqrt(s * s + c * c);
    return 10.0 * log10((rest / n) / (*amplitude * *amplitude / 2.0));
}

// From the rising zero crossings, placed between the samples.
static double frequency(int channel, size_t frames)
{
    double first = -1.0;
    double last = 0.0;
    int crossings = 0;
    for (size_t i = SETTLE + 1; i < frames - SETTLE; i++) {
        const double before = out[(i - 1) * 2 + channel];
        const double after = out[i * 2 + channel];
        if (before < 0.0 && after >= 0.0) {
            last = (double)(i - 1) - before / (after - before);
            first = first < 0.0 ? last : first;
            crossings++;
        }
    }
    TEST_ASSERT_GREATER_THAN_INT(100, crossings);
    return (crossings - 1) * (double)OUT_RATE / (last - first);
}

static void test_the_output_is_at_48000(void)
{
    const size_t made = convert();
    TEST_ASSERT_INT_WITHIN(128, OUT_RATE * SECONDS, (int)made);
}

static void test_a_1_khz_sine_keeps_its_pitch_and_is_clean(void)
{
    const size_t made = convert();
    TEST_ASSERT_FLOAT_WITHIN(LEFT_HZ * 0.005, LEFT_HZ, frequency(0, made));
    double amplitude = 0.0;
    const double noise = thd_n_db(0, LEFT_HZ, made, &amplitude);
    printf("THD+N at 1 kHz: %.1f dB\n", noise);
    TEST_ASSERT_TRUE(noise < -80.0);
    TEST_ASSERT_FLOAT_WITHIN(0.005, AMPLITUDE / 32768.0, amplitude);
}

static void test_the_channels_stay_apart(void)
{
    const size_t made = convert();
    TEST_ASSERT_FLOAT_WITHIN(RIGHT_HZ * 0.005, RIGHT_HZ, frequency(1, made));
    double amplitude = 0.0;
    TEST_ASSERT_TRUE(thd_n_db(1, RIGHT_HZ, made, &amplitude) < -80.0);
}

static void test_reset_forgets_what_it_held(void)
{
    (void)convert();
    aka_ap_resample_reset(resample);
    static const int16_t silence[AKA_AP_RESAMPLE_IN_MAX * 2];
    const size_t made = aka_ap_resample_run(resample, silence, AKA_AP_RESAMPLE_IN_MAX, out);
    for (size_t i = 0; i < made * 2; i++) {
        TEST_ASSERT_EQUAL_INT32(0, out[i]);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_output_is_at_48000);
    RUN_TEST(test_a_1_khz_sine_keeps_its_pitch_and_is_clean);
    RUN_TEST(test_the_channels_stay_apart);
    RUN_TEST(test_reset_forgets_what_it_held);
    return UNITY_END();
}
