// E-8: process hook, taps, sink and the CRC tap.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "fake_port.h"
#include "host_log.h"
#include "unity.h"

#define RATE 48000
#define FRAMES 9600
#define MIDDLE 2000 // well clear of the fades
#define KEPT 16384

static int32_t frames[FRAMES * 2];

typedef struct {
    int32_t samples[KEPT * 2];
    size_t count;
} record_t;

static record_t first_tap;
static record_t second_tap;
static record_t other_sink;
static int process_calls;
static int sink_opens;
static int sink_closes;

static void keep(record_t *record, const int32_t *block, size_t n)
{
    TEST_ASSERT_TRUE(record->count + n <= KEPT);
    memcpy(&record->samples[record->count * 2], block, n * 8);
    record->count += n;
}

static void tap(void *ctx, const int32_t *block, size_t n)
{
    keep(ctx, block, n);
}

static void invert(void *ctx, int32_t *block, size_t n)
{
    (void)ctx;
    process_calls++;
    for (size_t i = 0; i < n * 2; i++) {
        block[i] = -block[i];
    }
}

static esp_err_t other_open(void *ctx, int rate, int bits)
{
    (void)ctx;
    (void)rate;
    (void)bits;
    sink_opens++;
    return ESP_OK;
}

static esp_err_t other_write(void *ctx, const int32_t *block, size_t n, size_t *written,
                             uint32_t timeout_ms)
{
    (void)timeout_ms;
    keep(ctx, block, n);
    *written = n;
    return ESP_OK;
}

static void other_close(void *ctx)
{
    (void)ctx;
    sink_closes++;
}

static const aka_audio_sink_t sink = {other_open, other_write, other_close, &other_sink};

void setUp(void)
{
    fake_reset();
    memset(&first_tap, 0, sizeof(first_tap));
    memset(&second_tap, 0, sizeof(second_tap));
    memset(&other_sink, 0, sizeof(other_sink));
    process_calls = sink_opens = sink_closes = 0;
    for (size_t i = 0; i < FRAMES; i++) {
        frames[2 * i] = 1000000 + (int32_t)i * 7;
        frames[2 * i + 1] = -2000000 - (int32_t)i * 11;
    }
}

void tearDown(void)
{
    (void)aka_audio_remove_tap(tap, &first_tap);
    (void)aka_audio_remove_tap(tap, &second_tap);
}

static void play_all(uint32_t flags)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, flags));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FRAMES, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
}

static void the_process_function_changes_the_output(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_set_process(invert, NULL));
    play_all(0);
    TEST_ASSERT_EQUAL_INT32(-frames[2 * MIDDLE], fake_capture()[2 * MIDDLE]);
    TEST_ASSERT_EQUAL_INT32(-frames[2 * MIDDLE + 1], fake_capture()[2 * MIDDLE + 1]);
}

static void bit_perfect_leaves_every_sample(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_set_process(invert, NULL));
    play_all(AKA_AUDIO_BITPERFECT);
    TEST_ASSERT_EQUAL(0, process_calls);
    TEST_ASSERT_EQUAL_INT32_ARRAY(frames, fake_capture(), FRAMES * 2); // no fades either
    TEST_ASSERT_EQUAL_STRING("mute=1 format=48000/32 i2s_open delay=10 mute=0 "
                             "mute=1 delay=20 i2s_close",
                             fake_calls());
}

static void a_bit_perfect_stop_writes_nothing_more(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, AKA_AUDIO_BITPERFECT));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FRAMES, 0));
    fake_step(2);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_flush());
    TEST_ASSERT_EQUAL(2 * 480, fake_frames());
}

static bool fades[32];

static void note_fades(void *ctx, int32_t *block, size_t n)
{
    (void)ctx;
    (void)block;
    (void)n;
    TEST_ASSERT_TRUE(process_calls < 32);
    fades[process_calls++] = aka_audio_block_fades_in();
}

// True for one block: after a start, after a resume, after an underrun.
static void the_process_function_learns_of_a_fade_in(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_set_process(note_fades, NULL));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FRAMES, 0));
    fake_step(2);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(true));
    const int paused = process_calls; // the fade-out included
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(false));
    fake_play_out();
    fake_step(2); // runs dry
    const int starved = process_calls;
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, 960, 0));
    fake_step(8);
    TEST_ASSERT_EQUAL(starved + 2, process_calls);
    for (int i = 0; i < process_calls; i++) {
        TEST_ASSERT_EQUAL(i == 0 || i == paused || i == starved, fades[i]);
    }
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
}

static void both_taps_see_the_output(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_add_tap(tap, &first_tap));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_add_tap(tap, &second_tap));
    play_all(0);
    TEST_ASSERT_EQUAL(FRAMES, first_tap.count);
    TEST_ASSERT_EQUAL(FRAMES, second_tap.count);
    TEST_ASSERT_EQUAL_INT32_ARRAY(fake_capture(), first_tap.samples, FRAMES * 2);
    TEST_ASSERT_EQUAL_INT32_ARRAY(first_tap.samples, second_tap.samples, FRAMES * 2);
}

static void at_most_four_taps(void)
{
    int ctx[5];
    for (int i = 0; i < 4; i++) {
        TEST_ASSERT_EQUAL(ESP_OK, aka_audio_add_tap(tap, &ctx[i]));
    }
    TEST_ASSERT_EQUAL(ESP_ERR_NO_MEM, aka_audio_add_tap(tap, &ctx[4]));
    for (int i = 0; i < 4; i++) {
        TEST_ASSERT_EQUAL(ESP_OK, aka_audio_remove_tap(tap, &ctx[i]));
    }
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, aka_audio_remove_tap(tap, &ctx[0]));
}

static void switching_the_sink_during_playback(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FRAMES, 0));
    fake_step(3);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_set_sink(&sink));
    size_t to_i2s = fake_frames();
    fake_play_out();
    TEST_ASSERT_EQUAL(to_i2s, fake_frames()); // the old one gets nothing more
    TEST_ASSERT_EQUAL(1, sink_opens);
    TEST_ASSERT_EQUAL(FRAMES - 3 * 480 - 960, other_sink.count);
    TEST_ASSERT_EQUAL_INT32(0, other_sink.samples[0]); // fades in
    TEST_ASSERT_EQUAL_INT32(frames[2 * (3 * 480 + 960 + 500)], other_sink.samples[2 * 500]);

    fake_forget_calls();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_set_sink(NULL));
    TEST_ASSERT_EQUAL(1, sink_closes);
    TEST_ASSERT_EQUAL_STRING("mute=1 format=48000/32 i2s_open delay=10 mute=0", fake_calls());
}

static uint32_t reference_crc32(const void *data, size_t size)
{
    const uint8_t *bytes = data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; i++) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static void the_crc_tap_covers_every_frame_before_the_fades(void)
{
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, reference_crc32("123456789", 9));
    aka_host_log_reset();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, 1000, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    char expected[64];
    snprintf(expected, sizeof(expected), "audio: tap_crc32=%08x frames=1000\n",
             (unsigned)reference_crc32(frames, 1000 * 8));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(aka_host_log_text(), expected), expected);
}

static void a_format_change_ends_one_crc_and_starts_the_next(void)
{
    aka_host_log_reset();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, 1000, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(96000, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(&frames[2 * 1000], 500, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    char expected[64];
    snprintf(expected, sizeof(expected), "audio: tap_crc32=%08x frames=1000\n",
             (unsigned)reference_crc32(frames, 1000 * 8));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(aka_host_log_text(), expected), expected);
    snprintf(expected, sizeof(expected), "audio: tap_crc32=%08x frames=500\n",
             (unsigned)reference_crc32(&frames[2 * 1000], 500 * 8));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(aka_host_log_text(), expected), expected);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(the_process_function_changes_the_output);
    RUN_TEST(bit_perfect_leaves_every_sample);
    RUN_TEST(the_process_function_learns_of_a_fade_in);
    RUN_TEST(a_bit_perfect_stop_writes_nothing_more);
    RUN_TEST(both_taps_see_the_output);
    RUN_TEST(at_most_four_taps);
    RUN_TEST(switching_the_sink_during_playback);
    RUN_TEST(the_crc_tap_covers_every_frame_before_the_fades);
    RUN_TEST(a_format_change_ends_one_crc_and_starts_the_next);
    return UNITY_END();
}
