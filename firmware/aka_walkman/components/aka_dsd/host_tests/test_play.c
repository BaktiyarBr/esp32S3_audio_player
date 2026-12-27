// Playing a file: the real audio engine on its fake port, a fake DAC.
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "aka_cs43131.h"
#include "aka_dsd_port.h"
#include "aka_dsd_priv.h"
#include "dsd_files.h"
#include "esp_rom_crc.h"
#include "fake_port.h"
#include "host_log.h"
#include "unity.h"

#define BYTES 20000 // per channel
#define LEAD64 35280
#define LEAD128 70560

// ---------------- the fake DAC and port ----------------

static char dac_calls[512];
static int dop_failures;    // the next calls of set_dop(true) that fail
static int format_failures; // the next calls of set_format that fail
static esp_err_t mute_result;

static void record(const char *what, int value)
{
    const size_t used = strlen(dac_calls);
    snprintf(dac_calls + used, sizeof(dac_calls) - used, "%s=%d ", what, value);
}

esp_err_t aka_cs43131_mute(bool mute)
{
    record("mute", mute);
    return mute_result;
}

esp_err_t aka_cs43131_set_format(int rate, int bits)
{
    record("format", rate);
    TEST_ASSERT_EQUAL(24, bits);
    return format_failures-- > 0 ? ESP_FAIL : ESP_OK;
}

esp_err_t aka_cs43131_set_dop(bool dop)
{
    record("dop", dop);
    return dop && dop_failures-- > 0 ? ESP_FAIL : ESP_OK;
}

bool aka_dsd_port_audio_busy(void)
{
    return audio_state.open;
}

// The engine's sink, on its own fake, has unmuted when its output runs.
bool aka_dsd_port_dac_muted(void)
{
    return false;
}

void aka_dsd_port_delay_ms(uint32_t ms)
{
    fake_advance_ms(ms);
    fake_step((int)ms / 3); // a block is 1.4 to 2.7 ms long
}

// ---------------- helpers ----------------

static char path[DSD_PATH_MAX];
static const char *why;

void setUp(void)
{
    fake_reset();
    aka_host_log_reset();
    dac_calls[0] = '\0';
    dop_failures = 0;
    format_failures = 0;
    mute_result = ESP_OK;
    why = NULL;
}

void tearDown(void)
{
    unlink(path);
}

static void make(uint32_t rate, size_t bytes)
{
    const dsd_spec_t spec = {.rate = rate, .channels = 2, .bytes = bytes};
    dsd_write_dsf(path, &spec);
}

static void assert_logged(const char *text)
{
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(aka_host_log_text(), text), text);
}

static int32_t expected_word(size_t frame, int channel)
{
    const uint32_t marker = frame % 2 == 0 ? 0x05 : 0xFA;
    return (int32_t)(marker << 24 | (uint32_t)dsd_sound(channel, 2 * frame) << 16
                     | (uint32_t)dsd_sound(channel, 2 * frame + 1) << 8);
}

// Plays the file and checks what reached I2S and what was logged.
static void play_and_check(size_t lead, size_t bytes)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_dsd_play_begin(path, &why));
    aka_dsd_play_run();

    const size_t frames = bytes / 2;
    const int32_t *sent = fake_capture();
    TEST_ASSERT_GREATER_THAN(lead + frames, fake_frames());
    // Nothing but DoP ever reaches the DAC: no PCM zeros, no broken markers.
    TEST_ASSERT_TRUE(aka_dsd_markers_ok(sent, fake_frames()));
    uint32_t crc = 0;
    size_t words = 0;
    for (size_t i = 0; i < frames; i++) {
        for (int c = 0; c < 2; c++, words++) {
            const int32_t word = expected_word(i, c);
            TEST_ASSERT_EQUAL_HEX32(word, sent[2 * (lead + i) + c]);
            if (words < 100000) {
                crc = esp_rom_crc32_le(crc, (const uint8_t *)&word, sizeof(word));
            }
        }
    }
    char line[96];
    snprintf(line, sizeof(line), "I dsd: crc32_first100k=%08x", (unsigned)crc);
    assert_logged(line);
    snprintf(line, sizeof(line), "I dsd: done frames=%u underruns=0", (unsigned)frames);
    assert_logged(line);
    TEST_ASSERT_FALSE(aka_dsd_port_audio_busy());
}

// ---------------- tests ----------------

static void test_plays_dsd64(void)
{
    make(AKA_DSD_RATE_64, BYTES);
    play_and_check(LEAD64, BYTES);
    assert_logged("I dsd: dop rate=176400 channels=2 marker_ok=1");
    // Muted for every change of mode.
    TEST_ASSERT_EQUAL_STRING("mute=1 format=176400 dop=1 mute=1 mute=0 mute=1 dop=0 ",
                             dac_calls);
    TEST_ASSERT_NOT_NULL(strstr(fake_calls(), "format=176400/24 i2s_open"));
}

static void test_plays_dsd128(void)
{
    make(AKA_DSD_RATE_128, BYTES);
    play_and_check(LEAD128, BYTES);
    assert_logged("I dsd: dop rate=352800 channels=2 marker_ok=1");
    TEST_ASSERT_NOT_NULL(strstr(dac_calls, "format=352800 dop=1 "));
}

static void test_crc_covers_the_first_100000_words(void)
{
    make(AKA_DSD_RATE_64, 130000);
    play_and_check(LEAD64, 130000);
}

static void test_two_files_in_a_row(void)
{
    make(AKA_DSD_RATE_64, BYTES);
    play_and_check(LEAD64, BYTES);
    unlink(path);
    fake_reset();
    aka_host_log_reset();
    make(AKA_DSD_RATE_128, BYTES);
    play_and_check(LEAD128, BYTES);
}

static void test_a_failed_switch_is_repeated(void)
{
    dop_failures = 1;
    format_failures = 2;
    make(AKA_DSD_RATE_64, BYTES);
    play_and_check(LEAD64, BYTES);
    TEST_ASSERT_NOT_NULL(strstr(
        dac_calls, "mute=1 format=176400 format=176400 format=176400 dop=1 dop=1 "));
}

static void check_output_refused(esp_err_t expected)
{
    make(AKA_DSD_RATE_64, BYTES);
    TEST_ASSERT_EQUAL(expected, aka_dsd_play_begin(path, &why));
    TEST_ASSERT_NULL(why);
    TEST_ASSERT_FALSE(aka_dsd_port_audio_busy());
    TEST_ASSERT_EQUAL(0, fake_frames());
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "dsd: dop rate"));
}

static void test_a_switch_that_keeps_failing_ends_in_pcm(void)
{
    dop_failures = 100;
    check_output_refused(ESP_FAIL);
    TEST_ASSERT_NOT_NULL(strstr(dac_calls, "dop=1 dop=1 dop=1 mute=1 dop=0 "));
    unlink(path);
    fake_reset();
    dop_failures = 0;
    make(AKA_DSD_RATE_64, BYTES);
    play_and_check(LEAD64, BYTES);
}

static void test_dac_off(void)
{
    mute_result = ESP_ERR_INVALID_STATE;
    check_output_refused(ESP_ERR_INVALID_STATE);
    TEST_ASSERT_NULL(strstr(dac_calls, "dop=1"));
}

static void test_busy_engine_is_left_alone(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(44100, 16, 2, 0));
    make(AKA_DSD_RATE_64, BYTES);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_dsd_play_begin(path, &why));
    TEST_ASSERT_EQUAL_STRING("audio is busy", why);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_dsd_output_open(176400));
    TEST_ASSERT_EQUAL_STRING("", dac_calls);
    TEST_ASSERT_EQUAL(44100, audio_state.rate);
}

static void test_a_second_file_is_refused_while_one_plays(void)
{
    make(AKA_DSD_RATE_64, BYTES);
    TEST_ASSERT_EQUAL(ESP_OK, aka_dsd_play_begin(path, &why));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_dsd_play_begin(path, &why));
    TEST_ASSERT_EQUAL_STRING("audio is busy", why);
    aka_dsd_play_cancel();
    TEST_ASSERT_FALSE(aka_dsd_port_audio_busy());
}

static void test_bad_files_leave_the_dac_alone(void)
{
    make(2u * AKA_DSD_RATE_128, 64);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_SUPPORTED, aka_dsd_play_begin(path, &why));
    TEST_ASSERT_EQUAL_STRING("unsupported rate", why);
    unlink(path);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, aka_dsd_play_begin(path, &why));
    TEST_ASSERT_NULL(why);
    dsd_write_bytes(path, "fLaC", 4);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_SUPPORTED, aka_dsd_play_begin(path, &why));
    TEST_ASSERT_NULL(why);
    TEST_ASSERT_EQUAL_STRING("", dac_calls);
    TEST_ASSERT_FALSE(aka_dsd_port_audio_busy());
}

static void test_close_gives_up_on_a_stuck_output(void)
{
    path[0] = '\0';
    TEST_ASSERT_EQUAL(ESP_OK, aka_dsd_output_open(176400));
    fake_set_clock(false);
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, aka_dsd_output_close(0));
    assert_logged("E dsd: drain rc=ESP_ERR_TIMEOUT");
    TEST_ASSERT_FALSE(aka_dsd_port_audio_busy());
    TEST_ASSERT_NOT_NULL(strstr(dac_calls, "dop=0 "));
}

static void test_a_stopped_dac_clock_ends_the_file(void)
{
    make(AKA_DSD_RATE_64, BYTES);
    TEST_ASSERT_EQUAL(ESP_OK, aka_dsd_play_begin(path, &why));
    fake_set_clock(false);
    aka_dsd_play_run();
    assert_logged("E dsd: output failed rc=ESP_ERR_TIMEOUT");
    assert_logged("I dsd: done frames=");
    TEST_ASSERT_FALSE(aka_dsd_port_audio_busy());
    TEST_ASSERT_NOT_NULL(strstr(dac_calls, "dop=0 "));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_plays_dsd64);
    RUN_TEST(test_plays_dsd128);
    RUN_TEST(test_crc_covers_the_first_100000_words);
    RUN_TEST(test_two_files_in_a_row);
    RUN_TEST(test_a_failed_switch_is_repeated);
    RUN_TEST(test_a_switch_that_keeps_failing_ends_in_pcm);
    RUN_TEST(test_dac_off);
    RUN_TEST(test_busy_engine_is_left_alone);
    RUN_TEST(test_a_second_file_is_refused_while_one_plays);
    RUN_TEST(test_bad_files_leave_the_dac_alone);
    RUN_TEST(test_close_gives_up_on_a_stuck_output);
    RUN_TEST(test_a_stopped_dac_clock_ends_the_file);
    return UNITY_END();
}
