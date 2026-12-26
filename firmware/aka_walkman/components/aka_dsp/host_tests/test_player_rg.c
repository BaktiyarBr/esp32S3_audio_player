// aka_dsp behind the real player: which frames of the output get which gain.
#include <stdlib.h>

#include "aka_dsp_priv.h"
#include "aka_player.h"
#include "fake_player.h"
#include "fake_system.h"
#include "unity.h"

#define RATE 44100u
#define FRAMES 8000u // several chunks of the player
#define LEFT(i) ((int32_t)((uint32_t)((i) & 0xffff) << 16))
#define DITHER (2 << 16) // two steps of 16 bits
#define HALF_DB (-6.0206f)
#define QUARTER_DB (-12.0412f)

// As aka_dsp_port_idf.c does it.
esp_err_t __real_aka_audio_open(int rate, int bits, int channels, uint32_t flags);
esp_err_t __wrap_aka_audio_open(int rate, int bits, int channels, uint32_t flags);

esp_err_t __wrap_aka_audio_open(int rate, int bits, int channels, uint32_t flags)
{
    const esp_err_t err = __real_aka_audio_open(rate, bits, channels, flags);
    if (err == ESP_OK) {
        aka_dsp_stream_opened(rate, bits, flags);
    }
    return err;
}

void setUp(void)
{
    fake_reset();
    fake_system_reset();
    aka_dsp_control_reset();
    aka_dsp_start();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_dsp_set_rg_mode(AKA_DSP_RG_TRACK));
}

void tearDown(void)
{
    aka_player_stop();
}

static const char *wav(const char *name)
{
    return fake_wav(name, 2, RATE, FRAMES);
}

static void queue(const char *path)
{
    aka_queue_entry_t entry = {0};
    snprintf(entry.path, sizeof(entry.path), "%s", path);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_append(&entry));
}

// The track that starts at output frame `at` came out at `divisor`th level.
static void check_track(uint32_t at, int divisor)
{
    for (uint32_t i = 0; i < FRAMES; i++) {
        const int32_t left = fake_audio.capture[2 * (at + i)];
        const int32_t right = fake_audio.capture[2 * (at + i) + 1];
        if (divisor == 1) { // no gain: every bit
            TEST_ASSERT_EQUAL_INT32(LEFT(i), left);
            TEST_ASSERT_EQUAL_INT32(LEFT(0u - i), right);
        } else {
            TEST_ASSERT_INT32_WITHIN(DITHER, LEFT(i) / divisor, left);
            TEST_ASSERT_INT32_WITHIN(DITHER, LEFT(0u - i) / divisor, right);
        }
    }
}

static void test_a_file_played_by_its_path_gets_its_gain(void)
{
    fake_tag("dsp_a", HALF_DB, 0.4f);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(wav("dsp_a.wav")));
    fake_run(5000);
    TEST_ASSERT_EQUAL_UINT32(FRAMES, fake_audio.written);
    check_track(0, 2);
}

static void play_two(int first_divisor, int second_divisor)
{
    queue(wav("dsp_a.wav"));
    queue(wav("dsp_b.wav"));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    fake_run(5000);
    TEST_ASSERT_EQUAL_INT(1, fake_audio.opens); // joined without a gap
    TEST_ASSERT_EQUAL_UINT32(2 * FRAMES, fake_audio.written);
    TEST_ASSERT_EQUAL_INT(2, fake.tags_reads);
    check_track(0, first_divisor);
    check_track(FRAMES, second_divisor);
}

static void test_the_gain_ends_with_its_track_at_a_join(void)
{
    fake_tag("dsp_a", HALF_DB, 0.4f);
    play_two(2, 1);
}

static void test_the_gain_starts_with_its_track_at_a_join(void)
{
    fake_tag("dsp_b", QUARTER_DB, 0.4f);
    play_two(1, 4);
}

static void test_two_gains_meet_at_a_join(void)
{
    fake_tag("dsp_a", HALF_DB, 0.4f);
    fake_tag("dsp_b", QUARTER_DB, 0.4f);
    play_two(2, 4);
    TEST_ASSERT_EQUAL_UINT32(0, fake.waited_ms);
}

static void test_the_volume_command_of_the_local_session(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_cmd(AKA_SESSION_CMD_VOLUME, 12));
    TEST_ASSERT_EQUAL_INT(12, aka_dsp_volume());
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, aka_session_cmd(AKA_SESSION_CMD_VOLUME, 1000));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, aka_session_cmd(AKA_SESSION_CMD_VOLUME, -5));
    TEST_ASSERT_EQUAL_FLOAT(aka_dsp_volume_db(12), fake.volume_db);
}

// `tone` or `dsd` holds the output: the player does not open it, and what the
// filters know of the open stream stays true.
static void test_a_busy_output_changes_nothing(void)
{
    aka_dsp_shared_t before;
    aka_dsp_shared_t after;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_audio_open(48000, 24, AKA_AUDIO_CHANNELS, 0));
    aka_dsp_shared_read(&before);
    TEST_ASSERT_EQUAL_UINT32(48000, before.rate);
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_ALLOWED, aka_player_play(wav("dsp_a.wav")));
    aka_dsp_shared_read(&after);
    TEST_ASSERT_EQUAL_UINT32(48000, after.rate);
    TEST_ASSERT_EQUAL_UINT32(before.streams, after.streams);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_audio_close());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(wav("dsp_a.wav")));
    aka_dsp_shared_read(&after);
    TEST_ASSERT_EQUAL_UINT32(RATE, after.rate);
    TEST_ASSERT_EQUAL_INT(16, after.bits);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_file_played_by_its_path_gets_its_gain);
    RUN_TEST(test_the_gain_ends_with_its_track_at_a_join);
    RUN_TEST(test_the_gain_starts_with_its_track_at_a_join);
    RUN_TEST(test_two_gains_meet_at_a_join);
    RUN_TEST(test_the_volume_command_of_the_local_session);
    RUN_TEST(test_a_busy_output_changes_nothing);
    return UNITY_END();
}
