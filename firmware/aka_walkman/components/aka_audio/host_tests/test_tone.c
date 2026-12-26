// The tone generator and the jobs behind `tone` and `aswitch`.
#include <stdint.h>
#include <string.h>

#include "fake_port.h"
#include "host_log.h"
#include "unity.h"

#define PEAK 539423503 // -12 dBFS

static int32_t frames[1024 * 2];

void setUp(void)
{
    fake_reset();
    aka_host_log_reset();
}

void tearDown(void)
{
}

static void the_tone_is_a_sine_at_minus_12_dbfs(void)
{
    audio_tone_fill(frames, 48, 0, 1000, 48000, 3);
    TEST_ASSERT_EQUAL_INT32(0, frames[0]);
    TEST_ASSERT_INT32_WITHIN(1000, PEAK, frames[2 * 12]);
    TEST_ASSERT_INT32_WITHIN(1000, -PEAK, frames[2 * 36]);
    TEST_ASSERT_EQUAL_INT32(frames[2 * 12], frames[2 * 12 + 1]);
}

static void one_channel_leaves_the_other_silent(void)
{
    audio_tone_fill(frames, 48, 0, 1000, 48000, 1);
    TEST_ASSERT_NOT_EQUAL(0, frames[2 * 12]);
    TEST_ASSERT_EQUAL_INT32(0, frames[2 * 12 + 1]);
    audio_tone_fill(frames, 48, 0, 1000, 48000, 2);
    TEST_ASSERT_EQUAL_INT32(0, frames[2 * 12]);
    TEST_ASSERT_NOT_EQUAL(0, frames[2 * 12 + 1]);
}

static void the_tone_continues_across_blocks(void)
{
    int32_t whole[200 * 2];
    int32_t tail[100 * 2];
    audio_tone_fill(whole, 200, 0, 997, 44100, 3);
    audio_tone_fill(tail, 100, 100, 997, 44100, 3);
    TEST_ASSERT_EQUAL_INT32_ARRAY(&whole[200], tail, 200);
}

static void a_10s_tone_gives_exactly_its_frames(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, audio_tone_start(1000, 44100, 16, 10, 3));
    TEST_ASSERT_NOT_NULL(
        strstr(aka_host_log_text(), "audio: tone done frames=441000 underruns=0"));
    TEST_ASSERT_FALSE(audio_state.open);
}

static void a_tone_is_refused_while_a_stream_is_open(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(48000, 16, 2, 0));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, audio_tone_start(1000, 44100, 16, 1, 3));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, audio_switch_test_start());
}

static void the_switch_test_logs_each_change(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, audio_switch_test_start());
    const char *first = strstr(aka_host_log_text(), "audio: switch 44100->96000 ok");
    TEST_ASSERT_NOT_NULL(first);
    TEST_ASSERT_NOT_NULL(strstr(first, "audio: switch 96000->192000 ok"));
    TEST_ASSERT_NOT_NULL(strstr(first, "audio: switch 192000->48000 ok"));
    TEST_ASSERT_FALSE(audio_state.open);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(the_tone_is_a_sine_at_minus_12_dbfs);
    RUN_TEST(one_channel_leaves_the_other_silent);
    RUN_TEST(the_tone_continues_across_blocks);
    RUN_TEST(a_10s_tone_gives_exactly_its_frames);
    RUN_TEST(a_tone_is_refused_while_a_stream_is_open);
    RUN_TEST(the_switch_test_logs_each_change);
    return UNITY_END();
}
