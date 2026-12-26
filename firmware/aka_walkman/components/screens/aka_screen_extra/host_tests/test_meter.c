// The spectrum and VU sums: where a tone lands, silence, and the peak hold.
#include <math.h>
#include <string.h>

#include "aka_extra_meter.h"
#include "unity.h"

#define RATE 44100
#define TWO_PI 6.28318530717958647692
#define BAND_1K 6
#define BAND_1K5 7

static aka_extra_fft_t fft;
static aka_extra_ring_t ring;
static aka_extra_analyzer_t analyzer;

void setUp(void)
{
    memset(&ring, 0, sizeof(ring));
    memset(&analyzer, 0, sizeof(analyzer));
    aka_extra_fft_init(&fft);
}

void tearDown(void) {}

// A sine of `dbfs` at `hz`.
static void sine(int16_t *out, double hz, uint32_t rate, double dbfs)
{
    const double peak = pow(10.0, dbfs / 20.0) * 32767.0;
    for (int i = 0; i < AKA_EXTRA_FFT_SIZE; i++) {
        out[i] = (int16_t)lround(peak * sin(TWO_PI * hz * i / rate));
    }
}

// Stereo frames as the audio engine hands them on: one tone on each side.
static void play(double left_hz, double right_hz, size_t frames)
{
    static int32_t block[480 * 2];
    const double peak = pow(10.0, -6.0 / 20.0) * 2147483647.0;
    size_t at = 0;
    while (at < frames) {
        const size_t n = frames - at < 480 ? frames - at : 480;
        for (size_t i = 0; i < n; i++) {
            block[2 * i] = (int32_t)(peak * sin(TWO_PI * left_hz * (double)(at + i) / RATE));
            block[2 * i + 1] =
                (int32_t)(peak * sin(TWO_PI * right_hz * (double)(at + i) / RATE));
        }
        aka_extra_ring_push(&ring, block, n);
        at += n;
    }
}

static void tone_1khz_lands_in_the_band_that_holds_it(void)
{
    int16_t samples[AKA_EXTRA_FFT_SIZE];
    float db[AKA_EXTRA_BANDS];
    sine(samples, 1000, RATE, -12);

    aka_extra_spectrum(&fft, samples, RATE, db);

    TEST_ASSERT_EQUAL_INT(BAND_1K, aka_extra_band_of(1000));
    TEST_ASSERT_FLOAT_WITHIN(1.0f, -12.0f, db[BAND_1K]);
    for (int band = 0; band < AKA_EXTRA_BANDS; band++) {
        if (band != BAND_1K) {
            TEST_ASSERT_EQUAL_INT_MESSAGE(0, aka_extra_level_px(db[band], 39), "leak");
        }
    }
}

static void tone_lands_in_its_band_at_every_output_rate(void)
{
    static const uint32_t rates[] = {44100, 48000, 88200, 96000, 176400, 192000, 352800};
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); r++) {
        int16_t samples[AKA_EXTRA_FFT_SIZE];
        float db[AKA_EXTRA_BANDS];
        sine(samples, 4000, rates[r], -6);
        aka_extra_spectrum(&fft, samples, rates[r], db);
        const int expected = aka_extra_band_of(4000);
        for (int band = 0; band < AKA_EXTRA_BANDS; band++) {
            TEST_ASSERT_TRUE(isfinite(db[band]));
            TEST_ASSERT_TRUE(db[band] <= db[expected]);
        }
    }
}

static void two_tones_show_as_two_tall_bars(void)
{
    play(1000, 1500, 4096);

    const aka_extra_levels_t levels = aka_extra_analyze(&analyzer, &fft, &ring, 10);

    TEST_ASSERT_EQUAL_INT(BAND_1K5, aka_extra_band_of(1500));
    for (int band = 0; band < AKA_EXTRA_BANDS; band++) {
        if (band == BAND_1K || band == BAND_1K5) {
            TEST_ASSERT_GREATER_THAN_INT(25, levels.bars[band]);
        } else {
            TEST_ASSERT_LESS_THAN_INT(5, levels.bars[band]);
        }
    }
    TEST_ASSERT_GREATER_THAN_INT(50, levels.vu[0]);
    TEST_ASSERT_GREATER_THAN_INT(50, levels.vu[1]);
}

static void silence_gives_empty_bars_and_no_nan(void)
{
    int16_t samples[AKA_EXTRA_FFT_SIZE] = {0};
    float db[AKA_EXTRA_BANDS];

    aka_extra_spectrum(&fft, samples, RATE, db);

    for (int band = 0; band < AKA_EXTRA_BANDS; band++) {
        TEST_ASSERT_TRUE(isfinite(db[band]));
        TEST_ASSERT_EQUAL_INT(0, aka_extra_level_px(db[band], 39));
    }
    TEST_ASSERT_TRUE(isfinite(aka_extra_rms_db(samples, AKA_EXTRA_FFT_SIZE)));
    TEST_ASSERT_TRUE(isfinite(aka_extra_rms_db(samples, 0)));
    TEST_ASSERT_EQUAL_INT(0, aka_extra_level_px(NAN, 39));
}

static void all_zero_frames_leave_the_bars_at_zero(void)
{
    static const int32_t frames[1024 * 2];
    aka_extra_ring_push(&ring, frames, 1024);

    const aka_extra_levels_t levels = aka_extra_analyze(&analyzer, &fft, &ring, 10);

    for (int band = 0; band < AKA_EXTRA_BANDS; band++) {
        TEST_ASSERT_EQUAL_INT(0, levels.bars[band]);
        TEST_ASSERT_EQUAL_INT(0, levels.peaks[band]);
    }
    TEST_ASSERT_EQUAL_INT(0, levels.vu[0]);
    TEST_ASSERT_EQUAL_INT(0, levels.vu[1]);
}

static void peak_falls_one_pixel_every_60_ms(void)
{
    aka_extra_peak_t peak = aka_extra_peak_update((aka_extra_peak_t){0}, 20, 1000);

    TEST_ASSERT_EQUAL_INT(20, aka_extra_peak_px(peak, 1000));
    TEST_ASSERT_EQUAL_INT(20, aka_extra_peak_px(peak, 1059));
    TEST_ASSERT_EQUAL_INT(19, aka_extra_peak_px(peak, 1060));
    TEST_ASSERT_EQUAL_INT(10, aka_extra_peak_px(peak, 1600));
    TEST_ASSERT_EQUAL_INT(0, aka_extra_peak_px(peak, 9000));
    // Updates in between, as frames do, do not slow the fall.
    for (uint32_t t = 1000; t <= 1600; t += 66) {
        peak = aka_extra_peak_update(peak, 0, t);
    }
    TEST_ASSERT_EQUAL_INT(10, aka_extra_peak_px(peak, 1600));
    peak = aka_extra_peak_update(peak, 15, 1600);
    TEST_ASSERT_EQUAL_INT(15, aka_extra_peak_px(peak, 1600));
}

static void bars_drop_without_new_samples_and_peaks_stay_a_while(void)
{
    play(1000, 1000, 2048);
    const aka_extra_levels_t playing = aka_extra_analyze(&analyzer, &fft, &ring, 10);

    const aka_extra_levels_t paused = aka_extra_analyze(&analyzer, &fft, &ring, 130);

    TEST_ASSERT_GREATER_THAN_INT(25, playing.bars[BAND_1K]);
    TEST_ASSERT_EQUAL_INT(0, paused.bars[BAND_1K]);
    TEST_ASSERT_EQUAL_INT(playing.peaks[BAND_1K] - 2, paused.peaks[BAND_1K]);
}

static void dsd_sent_as_dop_shows_no_levels(void)
{
    static int32_t frames[1024 * 2];
    for (int i = 0; i < 1024; i++) {
        const uint32_t marker = i % 2 == 0 ? 0x05u : 0xFAu;
        frames[2 * i] = (int32_t)((marker << 24) | 0x00A5C300u);
        frames[2 * i + 1] = frames[2 * i];
    }
    aka_extra_ring_push(&ring, frames, 1024);

    const aka_extra_levels_t levels = aka_extra_analyze(&analyzer, &fft, &ring, 10);

    TEST_ASSERT_EQUAL_INT(0, levels.vu[0]);
    for (int band = 0; band < AKA_EXTRA_BANDS; band++) {
        TEST_ASSERT_EQUAL_INT(0, levels.bars[band]);
    }
}

static void output_rate_is_recognised_from_the_frame_count(void)
{
    TEST_ASSERT_EQUAL_UINT32(44100, aka_extra_rate_of(44100, 1000));
    TEST_ASSERT_EQUAL_UINT32(48000, aka_extra_rate_of(52800, 1100));
    TEST_ASSERT_EQUAL_UINT32(96000, aka_extra_rate_of(97000, 1000));
    TEST_ASSERT_EQUAL_UINT32(0, aka_extra_rate_of(20000, 1000)); // half paused
    TEST_ASSERT_EQUAL_UINT32(0, aka_extra_rate_of(0, 1000));
    TEST_ASSERT_EQUAL_UINT32(0, aka_extra_rate_of(44100, 0));
}

static void measured_rate_places_a_tone_of_a_96k_stream(void)
{
    static int32_t frames[960 * 2];
    uint32_t now = 0;
    aka_extra_levels_t levels = {0};
    size_t at = 0;
    for (int step = 0; step < 120; step++, now += 10) {
        for (int i = 0; i < 960; i++, at++) {
            frames[2 * i] = (int32_t)(1073741824.0 * sin(TWO_PI * 1000 * (double)at / 96000));
            frames[2 * i + 1] = frames[2 * i];
        }
        aka_extra_ring_push(&ring, frames, 960);
        levels = aka_extra_analyze(&analyzer, &fft, &ring, now);
    }

    TEST_ASSERT_EQUAL_UINT32(96000, analyzer.rate);
    TEST_ASSERT_GREATER_THAN_INT(25, levels.bars[BAND_1K]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(tone_1khz_lands_in_the_band_that_holds_it);
    RUN_TEST(tone_lands_in_its_band_at_every_output_rate);
    RUN_TEST(two_tones_show_as_two_tall_bars);
    RUN_TEST(silence_gives_empty_bars_and_no_nan);
    RUN_TEST(all_zero_frames_leave_the_bars_at_zero);
    RUN_TEST(peak_falls_one_pixel_every_60_ms);
    RUN_TEST(bars_drop_without_new_samples_and_peaks_stay_a_while);
    RUN_TEST(dsd_sent_as_dop_shows_no_levels);
    RUN_TEST(output_rate_is_recognised_from_the_frame_count);
    RUN_TEST(measured_rate_places_a_tone_of_a_96k_stream);
    return UNITY_END();
}
