// E-6: invalid use.
#include <stdint.h>

#include "fake_port.h"
#include "unity.h"

static int32_t frames[FAKE_RING_BYTES / sizeof(int32_t)]; // more than the ring holds

void setUp(void)
{
    fake_reset();
}

void tearDown(void)
{
}

static void write_while_closed_is_refused(void)
{
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_audio_write(frames, 16, 0));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_audio_flush());
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_audio_pause(true));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
}

static void zero_length_write_does_nothing(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, 0, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(48000, 16, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(NULL, 0, 0));
    TEST_ASSERT_EQUAL(0, audio_buffered_frames());
    TEST_ASSERT_EQUAL_STRING("", fake_calls());
}

static void unsupported_format_keeps_the_stream(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(44100, 16, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, 100, 0));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_audio_open(22050, 16, 2, 0));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_audio_open(48000, 20, 2, 0));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_audio_open(352800, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_audio_open(48000, 16, 1, 0));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_audio_open(48000, 16, 2, 0x80));
    TEST_ASSERT_EQUAL(44100, audio_state.rate);
    TEST_ASSERT_EQUAL(16, audio_state.bits);
    TEST_ASSERT_EQUAL(100, audio_buffered_frames());
    TEST_ASSERT_TRUE(audio_state.open);
}

static void every_listed_format_opens(void)
{
    const int rates[] = {44100, 48000, 88200, 96000, 176400, 192000};
    const int bits[] = {16, 24, 32};
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); r++) {
        for (size_t b = 0; b < sizeof(bits) / sizeof(bits[0]); b++) {
            TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(rates[r], bits[b], 2, 0));
        }
    }
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(352800, 24, 2, 0));
}

static void full_ring_takes_all_or_nothing(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(48000, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(true));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, 60000, 0));
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, aka_audio_write(frames, 10000, 100));
    TEST_ASSERT_EQUAL(60000, audio_buffered_frames());
}

static void a_short_stream_plays_on_close(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(48000, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, 100, 0));
    TEST_ASSERT_EQUAL_STRING("", fake_calls()); // below the start level
    aka_audio_stats_t before;
    aka_audio_stats(&before);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    aka_audio_stats_t after;
    aka_audio_stats(&after);
    TEST_ASSERT_EQUAL_UINT64(100, after.frames_out - before.frames_out);
    TEST_ASSERT_EQUAL_UINT32(before.underruns, after.underruns);
}

static void a_failed_start_is_reported(void)
{
    fake_fail_format(ESP_FAIL);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(48000, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_audio_write(frames, 9600, 0));
    TEST_ASSERT_FALSE(audio_state.active);
    TEST_ASSERT_FALSE(fake_pm_locked());
}

static void open_is_told(void)
{
    TEST_ASSERT_FALSE(aka_audio_is_open());
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(48000, 16, 2, 0));
    TEST_ASSERT_TRUE(aka_audio_is_open());
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    TEST_ASSERT_FALSE(aka_audio_is_open());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(write_while_closed_is_refused);
    RUN_TEST(open_is_told);
    RUN_TEST(zero_length_write_does_nothing);
    RUN_TEST(unsupported_format_keeps_the_stream);
    RUN_TEST(every_listed_format_opens);
    RUN_TEST(full_ring_takes_all_or_nothing);
    RUN_TEST(a_short_stream_plays_on_close);
    RUN_TEST(a_failed_start_is_reported);
    return UNITY_END();
}
