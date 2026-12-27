// A DoP stream: the DAC is in DoP mode whenever its frames are sent, it sees DoP
// on both sides of every mute, and nothing but DoP ever reaches it.
#include <string.h>

#include "fake_port.h"
#include "host_log.h"
#include "unity.h"

#define RATE 176400
#define FLAGS (AKA_AUDIO_BITPERFECT | AKA_AUDIO_DOP)
#define FRAMES 20000 // more than the output waits for before it starts
#define PRIME (RATE / 20 + AKA_AUDIO_DMA_BUFFERS * AKA_AUDIO_DMA_FRAMES) // 50 ms and the DMA
#define SILENCE 0x6969
#define SOUND 0x1234

static int32_t frames[FRAMES * 2];

static int32_t dop_word(size_t i, uint32_t bits)
{
    const uint32_t marker = i % 2 == 0 ? 0x05 : 0xFA;
    return (int32_t)(marker << 24 | bits << 8);
}

// `n` frames of the stream, numbered from `first`.
static void write_frames(size_t first, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        frames[2 * i] = frames[2 * i + 1] = dop_word(first + i, SOUND);
    }
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, n, 0));
}

// Every frame sent is DoP, with markers that alternate.
static void assert_all_dop(void)
{
    const int32_t *sent = fake_capture();
    for (size_t i = 0; i < fake_frames(); i++) {
        const uint32_t left = (uint32_t)sent[2 * i] >> 24;
        TEST_ASSERT_TRUE_MESSAGE(left == 0x05 || left == 0xFA, "not DoP");
        TEST_ASSERT_EQUAL_HEX32(sent[2 * i], sent[2 * i + 1]);
        if (i > 0) {
            TEST_ASSERT_NOT_EQUAL_MESSAGE((uint32_t)sent[2 * i - 2] >> 24, left, "marker twice");
        }
    }
}

static size_t frames_of(size_t from, size_t to, uint32_t bits)
{
    size_t count = 0;
    for (size_t i = from; i < to; i++) {
        count += ((uint32_t)fake_capture()[2 * i] >> 8 & 0xFFFF) == bits;
    }
    return count;
}

static void assert_called(const char *text)
{
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(fake_calls(), text), fake_calls());
}

static void start(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 24, 2, FLAGS));
    write_frames(0, FRAMES);
    TEST_ASSERT_TRUE(fake_dac_dop());
}

void setUp(void)
{
    fake_reset();
}

void tearDown(void)
{
}

static void the_dac_hears_dop_silence_before_it_is_unmuted(void)
{
    start();
    assert_called("mute=1 format=176400/24 dop=1 i2s_open delay=10 mute=0");
    const size_t primed = fake_frames_at_unmute();
    TEST_ASSERT_GREATER_OR_EQUAL(PRIME, primed);
    TEST_ASSERT_EQUAL(primed, frames_of(0, primed, SILENCE));
    fake_play_out();
    TEST_ASSERT_EQUAL(primed + FRAMES, fake_frames());
    assert_all_dop(); // the silence runs on into the stream
}

// The stream's first frame may carry either marker.
static void the_silence_runs_on_into_an_odd_frame(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 24, 2, FLAGS));
    write_frames(1, FRAMES);
    fake_play_out();
    assert_all_dop();
}

static void an_underrun_sends_dop_silence(void)
{
    start();
    fake_play_out();
    size_t before = fake_frames();
    fake_step(5); // nothing to play
    TEST_ASSERT_GREATER_THAN(before, fake_frames());
    TEST_ASSERT_EQUAL(fake_frames() - before, frames_of(before, fake_frames(), SILENCE));
    before = fake_frames();
    write_frames(FRAMES, 1001); // an odd number, then starved again
    fake_play_out();
    fake_step(5);
    TEST_ASSERT_EQUAL(1001, frames_of(before, fake_frames(), SOUND));
    write_frames(FRAMES + 1001, 1000);
    fake_play_out();
    assert_all_dop();
}

static void a_stop_sends_dop_silence_after_the_mute(void)
{
    start();
    fake_step(3);
    fake_forget_calls();
    size_t before = fake_frames();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(true));
    assert_called("mute=1 delay=20 i2s_close");
    TEST_ASSERT_GREATER_OR_EQUAL(PRIME, frames_of(before, fake_frames(), SILENCE));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(false));
    fake_play_out();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    assert_all_dop(); // across the stop, the start and the drain at the end
}

// The fake restart leaves the DAC in PCM, as for one that was off before it.
static void a_restarted_dac_is_back_in_dop_before_it_is_unmuted(void)
{
    start();
    fake_step(3);
    fake_forget_calls();
    const size_t before = fake_frames();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_restart());
    assert_called("dac_restart mute=1 format=176400/24 dop=1 i2s_open delay=10 mute=0");
    TEST_ASSERT_TRUE(fake_dac_dop());
    TEST_ASSERT_GREATER_OR_EQUAL(before + PRIME, fake_frames_at_unmute());
    fake_play_out();
    assert_all_dop();
}

// As after a DAC that was powered down during a pause and came back in PCM.
static void a_resume_puts_dop_back_before_it_unmutes(void)
{
    start();
    fake_step(3);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(true));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_restart()); // the DAC is in PCM now
    TEST_ASSERT_FALSE(fake_dac_dop());
    fake_forget_calls();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(false));
    assert_called("mute=1 format=176400/24 dop=1 i2s_open delay=10 mute=0");
}

static void a_dac_that_cannot_switch_to_dop_stays_muted(void)
{
    fake_fail_dop(ESP_FAIL);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 24, 2, FLAGS));
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_audio_write(frames, FRAMES, 0));
    TEST_ASSERT_NULL(strstr(fake_calls(), "mute=0"));
    TEST_ASSERT_NULL(strstr(fake_calls(), "i2s_open"));
    TEST_ASSERT_EQUAL(0, fake_frames());
}

static void a_pcm_stream_takes_the_dac_out_of_dop(void)
{
    start();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close()); // and nobody switches DoP off
    TEST_ASSERT_TRUE(fake_dac_dop());
    fake_forget_calls();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(48000, 24, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FRAMES, 0));
    assert_called("mute=1 format=48000/24 dop=0 i2s_open delay=10 mute=0");
    TEST_ASSERT_FALSE(fake_dac_dop());
}

static void without_a_clock_the_output_still_starts_and_reports_a_fault(void)
{
    fake_set_clock(false);
    start();
    assert_called("mute=0");
    for (int i = 0; i < 20; i++) {
        fake_step(1);
        audio_monitor_step(aka_audio_port_now_ms());
    }
    TEST_ASSERT_EQUAL(1, fake_fault_count());
    TEST_ASSERT_EQUAL(0, fake_frames());
}

static void dop_is_only_taken_bit_perfect(void)
{
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_audio_open(RATE, 24, 2, AKA_AUDIO_DOP));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(the_dac_hears_dop_silence_before_it_is_unmuted);
    RUN_TEST(the_silence_runs_on_into_an_odd_frame);
    RUN_TEST(an_underrun_sends_dop_silence);
    RUN_TEST(a_stop_sends_dop_silence_after_the_mute);
    RUN_TEST(a_restarted_dac_is_back_in_dop_before_it_is_unmuted);
    RUN_TEST(a_resume_puts_dop_back_before_it_unmutes);
    RUN_TEST(a_dac_that_cannot_switch_to_dop_stays_muted);
    RUN_TEST(a_pcm_stream_takes_the_dac_out_of_dop);
    RUN_TEST(without_a_clock_the_output_still_starts_and_reports_a_fault);
    RUN_TEST(dop_is_only_taken_bit_perfect);
    return UNITY_END();
}
