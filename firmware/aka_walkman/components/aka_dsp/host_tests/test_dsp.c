// The settings and the two hooks together.
#include <math.h>
#include <string.h>

#include "aka_dsp_priv.h"
#include "fake_system.h"
#include "host_log.h"
#include "unity.h"

#define FRAMES 4096

static int32_t source[FRAMES * 2];
static int32_t made[3 * FRAMES * 2];
static int32_t block[FRAMES * 2];

void setUp(void)
{
    fake_reset();
    aka_dsp_control_reset();
    aka_dsp_start();
    for (size_t i = 0; i < FRAMES * 2; i++) { // 24-bit samples at -24 dBFS
        source[i] = (int32_t)((uint32_t)((i * 7919) % 200000) << 8) - (100000 << 8);
    }
    aka_host_log_reset();
}

void tearDown(void) {}

static bool logged(const char *text)
{
    return strstr(aka_host_log_text(), text) != NULL;
}

// One chunk through the transform, as the player does it.
static void decode(void)
{
    TEST_ASSERT_EQUAL_UINT(FRAMES, fake.transform(NULL, source, FRAMES, made, 3 * FRAMES));
}

// One block through the process hook, as the engine does it.
static void feed(void)
{
    memcpy(block, source, sizeof(block));
    fake.process(NULL, block, 480);
}

static bool decoded_unchanged(void)
{
    return memcmp(source, made, sizeof(source)) == 0;
}

static bool fed_unchanged(void)
{
    return memcmp(source, block, sizeof(source)) == 0;
}

static void track_tag(float gain_db, float peak)
{
    fake.track_gain =
        (aka_tags_gain_t){.gain_db = gain_db, .peak = peak, .has_gain = true, .has_peak = true};
}

// Level of the last frame made against the source.
static double gain_db(void)
{
    const size_t at = 2 * (FRAMES - 1);
    return 20.0 * log10((double)made[at] / (double)source[at]);
}

static void test_start_sets_the_default_volume(void)
{
    TEST_ASSERT_EQUAL_FLOAT(-30.0f, fake.volume_db);
    TEST_ASSERT_EQUAL_INT(AKA_DSP_VOLUME_DEFAULT, aka_dsp_volume());
    TEST_ASSERT_NOT_NULL(fake.process);
    TEST_ASSERT_NOT_NULL(fake.transform);
}

static void test_volume_goes_to_the_dac(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_dsp_set_volume(0));
    TEST_ASSERT_EQUAL_FLOAT(-80.0f, fake.volume_db);
    TEST_ASSERT_EQUAL_INT(0, aka_dsp_volume());
}

static void test_bad_volume_changes_nothing(void)
{
    const int writes = fake.volume_writes;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_dsp_set_volume(101));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_dsp_set_volume(-1));
    TEST_ASSERT_EQUAL_INT(writes, fake.volume_writes);
    fake.volume_err = ESP_ERR_INVALID_STATE;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_dsp_set_volume(80));
    TEST_ASSERT_EQUAL_INT(AKA_DSP_VOLUME_DEFAULT, aka_dsp_volume());
}

static void test_by_default_nothing_is_changed(void)
{
    aka_dsp_stream_opened(44100, 16, 0);
    fake.current = "/sdcard/a.flac";
    track_tag(-8.0f, 0.5f);
    decode();
    feed();
    TEST_ASSERT_TRUE(decoded_unchanged());
    TEST_ASSERT_TRUE(fed_unchanged());
    TEST_ASSERT_EQUAL_INT(0, fake.tags_reads);
}

static void test_queued_track_gets_its_gain(void)
{
    aka_dsp_set_rg_mode(AKA_DSP_RG_TRACK);
    fake.current = "/sdcard/a.flac";
    track_tag(-8.0f, 0.5f);
    aka_dsp_stream_opened(44100, 24, 0);
    decode();
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -8.0f, (float)gain_db());
    decode();
    TEST_ASSERT_EQUAL_INT(1, fake.tags_reads);
    TEST_ASSERT_FALSE(logged("rg limited"));
}

static void test_limited_gain_is_logged(void)
{
    aka_dsp_set_rg_mode(AKA_DSP_RG_TRACK);
    aka_dsp_set_rg_preamp(2.0f);
    fake.current = "/sdcard/a.flac";
    track_tag(6.0f, 0.9f);
    aka_dsp_stream_opened(44100, 24, 0);
    decode();
    TEST_ASSERT_TRUE(logged("I dsp: rg limited"));
}

// E-9
static void test_no_tag_is_no_gain_and_no_error(void)
{
    aka_dsp_set_rg_mode(AKA_DSP_RG_TRACK);
    fake.current = "/sdcard/a.flac";
    aka_dsp_stream_opened(44100, 24, 0);
    decode();
    TEST_ASSERT_TRUE(decoded_unchanged());
    fake.current = "/sdcard/broken.flac";
    fake.tags_err = ESP_FAIL;
    decode();
    TEST_ASSERT_TRUE(decoded_unchanged());
    TEST_ASSERT_FALSE(logged("E "));
    TEST_ASSERT_FALSE(logged("W "));
}

static void test_next_entry_gets_its_own_gain_at_once(void)
{
    aka_dsp_set_rg_mode(AKA_DSP_RG_TRACK);
    fake.current = "/sdcard/a.flac";
    track_tag(-8.0f, 0.5f);
    aka_dsp_stream_opened(44100, 24, 0);
    decode();
    fake.current = "/sdcard/b.flac"; // joined without a new open
    track_tag(-2.0f, 0.5f);
    decode();
    const double first = 20.0 * log10((double)made[0] / (double)source[0]);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -2.0f, (float)first);
}

static void test_a_file_played_by_path_gets_no_gain(void)
{
    aka_dsp_set_rg_mode(AKA_DSP_RG_TRACK);
    fake.current = "/sdcard/a.flac";
    track_tag(-8.0f, 0.5f);
    aka_dsp_stream_opened(44100, 24, 0);
    decode();
    fake.current = NULL; // `play <path>`: a new stream, nothing in the queue
    aka_dsp_stream_opened(44100, 24, 0);
    decode();
    TEST_ASSERT_TRUE(decoded_unchanged());
}

static void test_removing_the_current_entry_keeps_its_gain(void)
{
    aka_dsp_set_rg_mode(AKA_DSP_RG_TRACK);
    fake.current = "/sdcard/a.flac";
    track_tag(-8.0f, 0.5f);
    aka_dsp_stream_opened(44100, 24, 0);
    decode();
    fake.current = NULL;
    decode();
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -8.0f, (float)gain_db());
}

static void test_a_queue_that_changes_while_read_gives_no_neighbour(void)
{
    aka_dsp_set_rg_mode(AKA_DSP_RG_TRACK);
    fake.current = "/sdcard/a.flac";
    track_tag(-8.0f, 0.5f);
    aka_dsp_stream_opened(44100, 24, 0);
    decode();
    fake.neighbour = "/sdcard/next.flac";
    fake.moves_on_get = 1;
    track_tag(-1.0f, 0.5f);
    decode();
    TEST_ASSERT_EQUAL_INT(1, fake.tags_reads);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -8.0f, (float)gain_db());
}

static void test_a_dac_that_comes_up_gets_the_volume_again(void)
{
    aka_dsp_set_volume(5);
    fake.volume_db = -30.0f; // the driver's default after `dac on`
    aka_dsp_dac_ready();
    TEST_ASSERT_EQUAL_FLOAT(aka_dsp_volume_db(5), fake.volume_db);
}

static void test_switching_replaygain_off_ramps_back(void)
{
    aka_dsp_set_rg_mode(AKA_DSP_RG_TRACK);
    fake.current = "/sdcard/a.flac";
    track_tag(-8.0f, 0.5f);
    aka_dsp_stream_opened(44100, 24, 0);
    decode();
    aka_dsp_set_rg_mode(AKA_DSP_RG_OFF);
    decode();
    const double first = 20.0 * log10((double)made[0] / (double)source[0]);
    TEST_ASSERT_FLOAT_WITHIN(0.1f, -8.0f, (float)first);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, (float)gain_db());
    decode();
    TEST_ASSERT_TRUE(decoded_unchanged());
}

static void test_bitperfect_stream_is_left_alone(void)
{
    aka_dsp_set_rg_mode(AKA_DSP_RG_TRACK);
    fake.current = "/sdcard/a.dsf";
    track_tag(-8.0f, 0.5f);
    aka_dsp_stream_opened(176400, 24, AKA_AUDIO_BITPERFECT);
    decode();
    TEST_ASSERT_TRUE(decoded_unchanged());
}

static void test_the_transform_hands_out_nothing_at_the_end(void)
{
    TEST_ASSERT_EQUAL_UINT(0, fake.transform(NULL, source, 0, made, 3 * FRAMES));
}

static void test_eq_preset_changes_the_sound_and_off_restores_it(void)
{
    aka_dsp_stream_opened(44100, 24, 0);
    feed();
    TEST_ASSERT_TRUE(fed_unchanged()); // Flat
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_WARM);
    feed();
    feed();
    TEST_ASSERT_FALSE(fed_unchanged());
    aka_dsp_set_eq_enabled(false);
    feed(); // ramps out within 441 frames
    feed();
    TEST_ASSERT_TRUE(fed_unchanged());
    aka_dsp_set_eq_enabled(true);
    feed();
    feed();
    TEST_ASSERT_FALSE(fed_unchanged());
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_FLAT);
    feed();
    feed();
    TEST_ASSERT_TRUE(fed_unchanged());
}

static void test_eq_is_bypassed_at_a_rate_without_filters(void)
{
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_WARM);
    aka_dsp_stream_opened(44100, 24, 0);
    feed();
    TEST_ASSERT_FALSE(logged("eq bypass"));
    aka_dsp_stream_opened(352800, 24, 0);
    TEST_ASSERT_TRUE(logged("dsp: eq bypass rate=352800"));
    feed();
    TEST_ASSERT_TRUE(fed_unchanged());
}

static void test_coefficients_follow_the_rate(void)
{
    aka_dsp_shared_t low;
    aka_dsp_shared_t high;
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_WARM);
    aka_dsp_stream_opened(44100, 24, 0);
    aka_dsp_shared_read(&low);
    aka_dsp_stream_opened(96000, 24, 0);
    aka_dsp_shared_read(&high);
    TEST_ASSERT_TRUE(high.coefs[5].g < low.coefs[5].g);
    TEST_ASSERT_EQUAL_UINT32(low.eq_restarts + 1, high.eq_restarts);
}

static void test_editing_a_band_makes_the_custom_preset(void)
{
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_WARM);
    const aka_dsp_band_t band = {.hz = 900.0f, .gain_db = -4.0f, .q = 2.0f};
    TEST_ASSERT_EQUAL(ESP_OK, aka_dsp_set_eq_band(5, &band));
    TEST_ASSERT_EQUAL(AKA_DSP_PRESET_CUSTOM, aka_dsp_eq_preset());
    aka_dsp_band_t got;
    TEST_ASSERT_EQUAL(ESP_OK, aka_dsp_eq_band(5, &got));
    TEST_ASSERT_EQUAL_FLOAT(900.0f, got.hz);
    TEST_ASSERT_EQUAL(ESP_OK, aka_dsp_eq_band(0, &got));
    TEST_ASSERT_EQUAL_FLOAT(2.0f, got.gain_db); // the rest of Warm
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_FLAT);
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_CUSTOM);
    aka_dsp_eq_band(5, &got);
    TEST_ASSERT_EQUAL_FLOAT(-4.0f, got.gain_db);
}

static void test_bad_values_are_refused(void)
{
    const aka_dsp_band_t bad[] = {
        {.hz = 10.0f, .gain_db = 0.0f, .q = 1.0f},   {.hz = 25000.0f, .gain_db = 0.0f, .q = 1.0f},
        {.hz = 100.0f, .gain_db = 13.0f, .q = 1.0f}, {.hz = 100.0f, .gain_db = -13.0f, .q = 1.0f},
        {.hz = 100.0f, .gain_db = 0.0f, .q = 0.2f},  {.hz = 100.0f, .gain_db = 0.0f, .q = 5.0f},
        {.hz = NAN, .gain_db = 0.0f, .q = 1.0f},     {.hz = 100.0f, .gain_db = INFINITY, .q = 1.0f},
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_dsp_set_eq_band(0, &bad[i]));
    }
    const aka_dsp_band_t fine = {.hz = 100.0f, .gain_db = 1.0f, .q = 1.0f};
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_dsp_set_eq_band(AKA_DSP_BANDS, &fine));
    TEST_ASSERT_EQUAL(AKA_DSP_PRESET_FLAT, aka_dsp_eq_preset());
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_dsp_set_rg_preamp(12.5f));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_dsp_set_rg_preamp(NAN));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_dsp_set_rg_mode(AKA_DSP_RG_COUNT));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_dsp_set_eq_preset(AKA_DSP_PRESET_COUNT));
}

static void test_cpu_share_is_of_the_time_the_audio_lasts(void)
{
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_WARM);
    aka_dsp_stream_opened(48000, 24, 0);
    fake.tick_us = 2000; // 2 ms of work for every 10 ms block
    for (int i = 0; i < 100; i++) {
        feed();
    }
    TEST_ASSERT_EQUAL_UINT(20, aka_dsp_cpu_pct());
    aka_dsp_set_eq_enabled(false);
    for (int i = 0; i < 201; i++) {
        feed();
    }
    TEST_ASSERT_EQUAL_UINT(0, aka_dsp_cpu_pct());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_start_sets_the_default_volume);
    RUN_TEST(test_volume_goes_to_the_dac);
    RUN_TEST(test_bad_volume_changes_nothing);
    RUN_TEST(test_by_default_nothing_is_changed);
    RUN_TEST(test_queued_track_gets_its_gain);
    RUN_TEST(test_limited_gain_is_logged);
    RUN_TEST(test_no_tag_is_no_gain_and_no_error);
    RUN_TEST(test_next_entry_gets_its_own_gain_at_once);
    RUN_TEST(test_a_file_played_by_path_gets_no_gain);
    RUN_TEST(test_removing_the_current_entry_keeps_its_gain);
    RUN_TEST(test_a_queue_that_changes_while_read_gives_no_neighbour);
    RUN_TEST(test_a_dac_that_comes_up_gets_the_volume_again);
    RUN_TEST(test_switching_replaygain_off_ramps_back);
    RUN_TEST(test_bitperfect_stream_is_left_alone);
    RUN_TEST(test_the_transform_hands_out_nothing_at_the_end);
    RUN_TEST(test_eq_preset_changes_the_sound_and_off_restores_it);
    RUN_TEST(test_eq_is_bypassed_at_a_rate_without_filters);
    RUN_TEST(test_coefficients_follow_the_rate);
    RUN_TEST(test_editing_a_band_makes_the_custom_preset);
    RUN_TEST(test_bad_values_are_refused);
    RUN_TEST(test_cpu_share_is_of_the_time_the_audio_lasts);
    return UNITY_END();
}
