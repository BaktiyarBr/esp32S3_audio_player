// E-7: underrun recovery, and the fades around it.
#include <stdint.h>
#include <string.h>

#include "fake_port.h"
#include "host_log.h"
#include "unity.h"

#define RATE 48000
#define FADE_IN 480   // 10 ms
#define FADE_OUT 960  // 20 ms
#define FIRST 9600    // 200 ms
#define SECOND 4800   // 100 ms
#define BASE (1 << 24)

static int32_t frames[(FIRST + SECOND) * 2];

// Every frame is different, so a repeated one would show.
static int32_t value(size_t i)
{
    return BASE + (int32_t)i * 16;
}

void setUp(void)
{
    fake_reset();
    for (size_t i = 0; i < FIRST + SECOND; i++) {
        frames[2 * i] = value(i);
        frames[2 * i + 1] = -value(i);
    }
}

void tearDown(void)
{
}

static int32_t faded(size_t i, size_t step, size_t length)
{
    return (int32_t)((int64_t)value(i) * (int64_t)step / (int64_t)length);
}

static void starved_for_100ms_counts_once_and_fades_back_in(void)
{
    aka_audio_stats_t before;
    aka_audio_stats(&before);
    aka_host_log_reset();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FIRST, 0));
    fake_play_out();
    size_t played = fake_frames();
    TEST_ASSERT_EQUAL(FIRST, played);

    fake_step(10); // 10 blocks of 10 ms with nothing to play
    size_t resumed = fake_frames();
    TEST_ASSERT_EQUAL(played + SECOND, resumed);
    for (size_t i = played; i < resumed; i++) {
        TEST_ASSERT_EQUAL_INT32(0, fake_capture()[2 * i]); // silence, no repeats
    }

    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(&frames[FIRST * 2], SECOND, 0));
    fake_play_out();
    TEST_ASSERT_EQUAL(resumed + SECOND, fake_frames());
    for (size_t k = 0; k < SECOND; k++) {
        int32_t expected = k < FADE_IN ? faded(FIRST + k, k, FADE_IN) : value(FIRST + k);
        TEST_ASSERT_EQUAL_INT32(expected, fake_capture()[2 * (resumed + k)]);
    }

    aka_audio_stats_t after;
    aka_audio_stats(&after);
    TEST_ASSERT_EQUAL_UINT32(1, after.underruns - before.underruns);
    TEST_ASSERT_EQUAL_UINT64(FIRST + SECOND, after.frames_out - before.frames_out);
    audio_monitor_step(aka_audio_port_now_ms() + 2000);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "audio: underruns=1"));
}

static void start_fades_in_and_close_fades_out(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FIRST, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    const int32_t *out = fake_capture();
    for (size_t i = 0; i < FIRST; i++) {
        int32_t expected = value(i);
        if (i < FADE_IN) {
            expected = faded(i, i, FADE_IN);
        } else if (i >= FIRST - FADE_OUT) {
            expected = faded(i, FIRST - 1 - i, FADE_OUT);
        }
        TEST_ASSERT_EQUAL_INT32(expected, out[2 * i]);
    }
    for (size_t i = FIRST; i < fake_frames(); i++) {
        TEST_ASSERT_EQUAL_INT32(0, out[2 * i]);
    }
    // The last frame has left the DMA buffers before the DAC is muted.
    TEST_ASSERT_GREATER_OR_EQUAL(FIRST + AKA_AUDIO_DMA_BUFFERS * AKA_AUDIO_DMA_FRAMES,
                                 fake_frames());
    TEST_ASSERT_EQUAL_STRING("mute=1 format=48000/32 i2s_open delay=10 mute=0 "
                             "mute=1 delay=10 i2s_close",
                             fake_calls());
}

static void a_rate_change_fades_out_mutes_and_fades_in(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FIRST, 0));
    fake_forget_calls();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(96000, 24, 2, 0));
    TEST_ASSERT_EQUAL_STRING("mute=1 delay=10 i2s_close", fake_calls());
    TEST_ASSERT_EQUAL_INT32(0, fake_capture()[2 * (FIRST - 1)]);
    size_t start = fake_frames();
    fake_forget_calls();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FIRST, 0));
    fake_play_out();
    TEST_ASSERT_EQUAL_STRING("mute=1 format=96000/24 i2s_open delay=10 mute=0", fake_calls());
    TEST_ASSERT_EQUAL_INT32(0, fake_capture()[2 * start]);
    TEST_ASSERT_EQUAL_INT32(faded(480, 480, 960), fake_capture()[2 * (start + 480)]);
}

static void pause_fades_out_and_keeps_the_rest(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FIRST, 0));
    fake_step(4);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(true));
    TEST_ASSERT_FALSE(audio_state.active);
    TEST_ASSERT_EQUAL(FIRST - 4 * 480 - FADE_OUT, audio_buffered_frames());
    TEST_ASSERT_EQUAL_INT32(0, fake_capture()[2 * (4 * 480 + FADE_OUT - 1)]);

    size_t resumed = fake_frames();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(false));
    fake_play_out();
    TEST_ASSERT_EQUAL_INT32(faded(4 * 480 + FADE_OUT + 100, 100, FADE_IN),
                            fake_capture()[2 * (resumed + 100)]);
}

static void flush_drops_the_rest(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FIRST, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_flush());
    TEST_ASSERT_EQUAL(0, audio_buffered_frames());
    TEST_ASSERT_TRUE(audio_state.open);
    TEST_ASSERT_FALSE(audio_state.active);
}

// A source that writes at playback speed leaves less than a fade-out buffered.
static void pause_with_little_buffered_still_fades_out(void)
{
    const size_t block = 480;
    const size_t played = FIRST - block; // 10 ms are left
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FIRST, 0));
    fake_step((int)(played / block));
    aka_audio_stats_t before;
    aka_audio_stats(&before);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(true));
    const int32_t *out = fake_capture();
    for (size_t k = 0; k < FADE_OUT; k++) {
        size_t i = played + k < FIRST ? played + k : FIRST - 1; // then held
        TEST_ASSERT_EQUAL_INT32(faded(i, FADE_OUT - 1 - k, FADE_OUT), out[2 * (played + k)]);
    }
    aka_audio_stats_t after;
    aka_audio_stats(&after);
    TEST_ASSERT_EQUAL_UINT64(block, after.frames_out - before.frames_out);
}

static void stop_with_an_empty_ring_ramps_the_last_sample_down(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FIRST, 0));
    fake_step(FIRST / 480);
    TEST_ASSERT_EQUAL(0, audio_buffered_frames());
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_flush());
    const int32_t *out = fake_capture();
    TEST_ASSERT_EQUAL_INT32(faded(FIRST - 1, FADE_OUT - 1, FADE_OUT), out[2 * FIRST]);
    TEST_ASSERT_EQUAL_INT32(faded(FIRST - 1, FADE_OUT / 2 - 1, FADE_OUT),
                            out[2 * (FIRST + FADE_OUT / 2)]);
    TEST_ASSERT_EQUAL_INT32(0, out[2 * (FIRST + FADE_OUT - 1)]);
}

static void stop_while_starved_stays_silent(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FIRST, 0));
    fake_step(FIRST / 480 + 1); // one block of silence
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_flush());
    for (size_t i = FIRST; i < fake_frames(); i++) {
        TEST_ASSERT_EQUAL_INT32(0, fake_capture()[2 * i]);
    }
}

// Starved, then new frames are buffered but none has been played yet.
static void starve_and_refill(size_t refill)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FIRST, 0));
    fake_step(FIRST / 480 + 1);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(&frames[FIRST * 2], refill, 0));
}

static void pause_just_after_an_underrun_stays_silent_and_keeps_the_frames(void)
{
    starve_and_refill(SECOND);
    size_t heard = fake_frames();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(true));
    for (size_t i = heard; i < fake_frames(); i++) {
        TEST_ASSERT_EQUAL_INT32(0, fake_capture()[2 * i]);
    }
    TEST_ASSERT_EQUAL(SECOND, audio_buffered_frames());
}

static void close_just_after_an_underrun_fades_the_rest_in_and_out(void)
{
    starve_and_refill(FADE_IN);
    size_t heard = fake_frames();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    const int32_t *out = fake_capture();
    TEST_ASSERT_EQUAL_INT32(0, out[2 * heard]);
    for (size_t k = 1; k < FADE_OUT; k++) {
        int32_t step = out[2 * (heard + k)] - out[2 * (heard + k - 1)];
        TEST_ASSERT_INT32_WITHIN(BASE / FADE_IN + 1024, 0, step); // no jump
    }
    TEST_ASSERT_EQUAL_INT32(0, out[2 * (heard + FADE_OUT - 1)]);
}

static void many_underruns_in_a_second_are_a_fault(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FIRST, 0));
    fake_play_out();
    fake_advance_ms(1000);
    fake_step(1); // silence still counts as progress on the clock
    audio_monitor_step(aka_audio_port_now_ms()); // a new window starts
    for (int i = 0; i < 52; i++) {
        fake_step(1); // starved
        TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, 10, 0));
        fake_step(1);
    }
    audio_monitor_step(aka_audio_port_now_ms());
    audio_monitor_step(aka_audio_port_now_ms());
    TEST_ASSERT_EQUAL(1, fake_fault_count());
    TEST_ASSERT_EQUAL(AKA_AUDIO_FAULT_UNDERRUNS, fake_last_fault().reason);
}

static void dma_underflows_count_as_underruns(void)
{
    aka_audio_stats_t before;
    aka_audio_stats(&before);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FIRST, 0));
    fake_set_underflows(3);
    fake_step(1);
    fake_step(1); // the same total is not counted again
    aka_audio_stats_t after;
    aka_audio_stats(&after);
    TEST_ASSERT_EQUAL_UINT32(3, after.underruns - before.underruns);
}

static aka_audio_stats_t stats_now(void)
{
    aka_audio_stats_t stats;
    aka_audio_stats(&stats);
    return stats;
}

// Shorter than the start level: close() starts it, and the feed task runs at
// once. It must already know that it is to drain.
static void a_short_sound_fades_out_without_an_underrun(void)
{
    fake_set_preempting(100);
    uint32_t before = stats_now().underruns;
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, 2400, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    TEST_ASSERT_EQUAL_UINT32(before, stats_now().underruns);
    TEST_ASSERT_EQUAL_INT32(faded(2400 - 480, 479, FADE_OUT), fake_capture()[2 * (2400 - 480)]);
    TEST_ASSERT_EQUAL_INT32(0, fake_capture()[2 * 2399]);
}

static esp_err_t late_write;

static void write_more(void)
{
    late_write = aka_audio_write(frames, 480, 0);
}

static void close_refuses_a_writer_that_keeps_going(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FIRST, 0));
    late_write = ESP_OK;
    fake_on_wait(write_more);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, late_write);

    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FIRST, 0));
    late_write = ESP_OK;
    fake_on_wait(write_more);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(96000, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, late_write);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, 480, 0)); // the new stream
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(starved_for_100ms_counts_once_and_fades_back_in);
    RUN_TEST(start_fades_in_and_close_fades_out);
    RUN_TEST(a_rate_change_fades_out_mutes_and_fades_in);
    RUN_TEST(pause_fades_out_and_keeps_the_rest);
    RUN_TEST(flush_drops_the_rest);
    RUN_TEST(pause_with_little_buffered_still_fades_out);
    RUN_TEST(stop_with_an_empty_ring_ramps_the_last_sample_down);
    RUN_TEST(stop_while_starved_stays_silent);
    RUN_TEST(pause_just_after_an_underrun_stays_silent_and_keeps_the_frames);
    RUN_TEST(close_just_after_an_underrun_fades_the_rest_in_and_out);
    RUN_TEST(many_underruns_in_a_second_are_a_fault);
    RUN_TEST(dma_underflows_count_as_underruns);
    RUN_TEST(a_short_sound_fades_out_without_an_underrun);
    RUN_TEST(close_refuses_a_writer_that_keeps_going);
    return UNITY_END();
}
