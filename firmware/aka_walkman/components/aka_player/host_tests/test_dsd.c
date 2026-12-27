// DSD through the player: which way a track goes, the switches between PCM and
// DoP in both directions, the transport commands and what happens when the DAC
// fails. The DSD decoder and DoP output are the real ones; the engine and the
// DAC are fakes that count everything that must never be heard.
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "aka_player.h"
#include "audio_files.h"
#include "dsd_files.h"
#include "fake_player.h"
#include "host_log.h"
#include "unity.h"

#define LEAD64 35280u  // DoP silence in front of a DSD64 track
#define SHORT_BYTES 4000u  // per channel: 2000 DoP frames, 11 ms
#define LONG_BYTES 352800u // 176400 DoP frames, 1 s
#define PCM_FRAMES 4000u
#define LEFT(i) ((int32_t)((uint32_t)((i) & 0xffff) << 16))
#define FILES_MAX 4

static char files[FILES_MAX][DSD_PATH_MAX];
static size_t file_count;

static const char *dsd(uint32_t rate, size_t bytes)
{
    TEST_ASSERT_LESS_THAN(FILES_MAX, file_count);
    char *path = files[file_count++];
    const dsd_spec_t spec = {.rate = rate, .channels = 2, .bytes = bytes};
    dsd_write_dsf(path, &spec);
    return path;
}

static const char *dsd64(size_t bytes)
{
    return dsd(2822400, bytes);
}

static const char *wav_of(uint32_t rate, uint32_t frames)
{
    static int number;
    char name[16];
    snprintf(name, sizeof(name), "d%d.wav", number++);
    return fake_wav(name, 2, rate, frames);
}

static const char *wav(uint32_t rate)
{
    return wav_of(rate, PCM_FRAMES);
}

// 24-bit silence: the bit depth that a DSD track's output is called.
static const char *wav24(uint32_t rate)
{
    static const uint8_t samples[PCM_FRAMES * 6];
    static blob_t blob;
    make_wav(&blob, 2, rate, 24, samples, sizeof(samples));
    return save("player_d24.wav", &blob);
}

static void queue(const char *path)
{
    aka_queue_entry_t entry = {0};
    snprintf(entry.path, sizeof(entry.path), "%s", path);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_append(&entry));
}

static void logged(const char *text)
{
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(aka_host_log_text(), text), text);
}

static void traced(const char *text)
{
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(fake_dac.trace, text), fake_dac.trace);
}

static void forget_trace(void)
{
    fake_dac.trace[0] = '\0';
}

static aka_session_info_t now_playing(void)
{
    aka_session_info_t info;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_info(&info));
    return info;
}

// Nothing is open, the DAC is back in PCM and muted.
static void assert_stopped_quietly(void)
{
    TEST_ASSERT_FALSE(fake_audio.open);
    TEST_ASSERT_FALSE(fake_dac.dop);
    TEST_ASSERT_TRUE(fake_dac.muted);
}

void setUp(void)
{
    fake_reset();
    file_count = 0;
}

// The same for every test: no sound at any time that was not meant to be heard.
void tearDown(void)
{
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, fake_dac.wrong_mode, fake_dac.trace);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, fake_dac.broken_markers, fake_dac.trace);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, fake_dac.stopped_loud, fake_dac.trace);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, fake_dac.switched_loud, fake_dac.trace);
    for (size_t i = 0; i < file_count; i++) {
        unlink(files[i]);
    }
}

// ---------------- the way a track goes ----------------

static int32_t dop_word(size_t frame, int channel)
{
    const uint32_t marker = frame % 2 == 0 ? 0x05 : 0xFA;
    return (int32_t)(marker << 24 | (uint32_t)dsd_sound(channel, 2 * frame) << 16
                     | (uint32_t)dsd_sound(channel, 2 * frame + 1) << 8);
}

static void assert_captured_dop(size_t at, size_t frames)
{
    for (size_t i = 0; i < frames; i++) {
        TEST_ASSERT_EQUAL_HEX32(dop_word(i, 0), fake_audio.capture[2 * (at + i)]);
        TEST_ASSERT_EQUAL_HEX32(dop_word(i, 1), fake_audio.capture[2 * (at + i) + 1]);
    }
}

static void test_a_dsd_file_goes_out_as_dop(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(dsd64(SHORT_BYTES)));
    logged("rate=176400 bits=24\n");
    // These files have no extension, which would stand in front.
    TEST_ASSERT_EQUAL_STRING("1/176.4", now_playing().format);
    fake_run(5000);
    logged("play: end file=");
    // Muted while DoP goes on, until the DAC receives it, and again at the end.
    TEST_ASSERT_EQUAL_STRING("open176400bp mute format176400 dop-on dop mute unmute dop "
                             "mute flush dop-off close ",
                             fake_dac.trace);
    assert_captured_dop(LEAD64, SHORT_BYTES / 2);
    assert_stopped_quietly();
}

static void test_dsd128_has_its_own_rate(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(dsd(5644800, SHORT_BYTES)));
    fake_run(5000);
    traced("open352800bp mute format352800 dop-on ");
    assert_stopped_quietly();
}

// Halves every sample: on DoP words that would be noise.
static size_t halve(void *ctx, const int32_t *in, size_t n, int32_t *out, size_t out_max)
{
    *(int *)ctx += 1;
    n = n < out_max ? n : out_max;
    for (size_t i = 0; i < 2 * n; i++) {
        out[i] = in[i] / 2;
    }
    return n;
}

static void test_the_transform_never_sees_dsd(void)
{
    static int calls;
    calls = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_set_transform(halve, &calls));

    queue(dsd64(SHORT_BYTES));
    queue(wav(44100));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    fake_run(100);
    fake_run(5000);

    assert_captured_dop(LEAD64, SHORT_BYTES / 2);
    TEST_ASSERT_GREATER_THAN(0, calls); // the PCM track went through it
}

// ---------------- switching both ways ----------------

static void test_the_queue_switches_between_pcm_and_dsd(void)
{
    queue(wav(44100));
    queue(dsd64(SHORT_BYTES));
    queue(wav(44100));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    fake_run(10000);

    logged("play: queue end\n");
    TEST_ASSERT_EQUAL_INT(3, fake_audio.opens);
    traced("open44100 pcm close open176400bp mute format176400 dop-on dop mute unmute dop "
           "mute flush dop-off close open44100 pcm close ");
    TEST_ASSERT_FALSE(fake_dac.dop);
}

// A PCM file at the DoP carrier rate would pass for one that can follow without
// a gap, straight into a DAC that is in DoP mode.
static void test_nothing_joins_a_dsd_stream(void)
{
    queue(dsd64(SHORT_BYTES));
    queue(wav24(176400)); // same rate and bit depth as DoP
    queue(dsd64(SHORT_BYTES));
    queue(dsd64(SHORT_BYTES));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    fake_run(20000);

    logged("play: queue end\n");
    TEST_ASSERT_EQUAL_INT(4, fake_audio.opens);
    traced("dop-off close open176400 pcm close open176400bp ");
    assert_stopped_quietly();
}

static void test_next_and_prev_between_dsd_and_pcm(void)
{
    queue(dsd64(LONG_BYTES));
    queue(wav_of(44100, 44100));
    queue(dsd(5644800, LONG_BYTES));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    fake_run(100);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_next());
    traced("mute flush mute flush dop-off close open44100 pcm ");
    fake_run(20);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_next());
    fake_run(100);
    TEST_ASSERT_TRUE(fake_dac.dop);
    TEST_ASSERT_EQUAL_INT(352800, fake_audio.rate);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_prev());
    fake_run(20);
    TEST_ASSERT_FALSE(fake_dac.dop);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_prev());
    TEST_ASSERT_TRUE(fake_dac.dop);
    TEST_ASSERT_EQUAL_INT(176400, fake_audio.rate);
}

static void test_stop(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(dsd64(LONG_BYTES)));
    fake_run(300);
    forget_trace();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_stop());
    TEST_ASSERT_EQUAL_STRING("mute flush mute flush dop-off close ", fake_dac.trace);
    assert_stopped_quietly();
}

// ---------------- pause and seek ----------------

static void test_pause_and_resume(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(dsd64(LONG_BYTES)));
    fake_run(300);
    forget_trace();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_pause());
    TEST_ASSERT_EQUAL_STRING("mute pause ", fake_dac.trace);
    fake_run(1000);
    TEST_ASSERT_TRUE(fake_dac.muted);

    forget_trace();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_resume());
    TEST_ASSERT_EQUAL_STRING("resume mute unmute ", fake_dac.trace);
    fake_run(5000);
    logged("play: end file=");
    assert_stopped_quietly();
}

static void test_a_resume_that_fails_stays_paused_and_silent(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(dsd64(LONG_BYTES)));
    fake_run(300);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_pause());
    fake_dac.unmute_fails = true;

    TEST_ASSERT_EQUAL_INT(ESP_FAIL, aka_player_resume());

    TEST_ASSERT_TRUE(fake_audio.paused);
    TEST_ASSERT_TRUE(fake_dac.muted);
    TEST_ASSERT_EQUAL_INT(AKA_SESSION_PAUSED, now_playing().state);
    fake_dac.unmute_fails = false;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_resume());
    TEST_ASSERT_FALSE(fake_dac.muted);
}

static void test_stop_while_paused(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(dsd64(LONG_BYTES)));
    fake_run(300);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_pause());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_stop());
    assert_stopped_quietly();
}

static void test_skipping_while_paused_stays_paused(void)
{
    queue(wav(44100));
    queue(dsd64(LONG_BYTES));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_pause());
    forget_trace();

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_next());
    fake_run(200);

    TEST_ASSERT_NULL(strstr(fake_dac.trace, "unmute"));
    TEST_ASSERT_TRUE(fake_dac.muted);
    TEST_ASSERT_TRUE(fake_audio.paused);
    forget_trace();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_resume());
    traced("resume mute unmute ");
}

static void test_seek(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(dsd64(LONG_BYTES)));
    fake_run(100);
    forget_trace();

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_seek(600));

    traced("mute pause mute flush resume dop mute unmute dop ");
    TEST_ASSERT_EQUAL_UINT32(600, now_playing().position_ms);
    // Position counts the file only: the first 150 ms heard are still silence.
    fake_run(250);
    TEST_ASSERT_UINT32_WITHIN(15, 700, now_playing().position_ms);
    fake_run(5000);
    logged("play: end file=");
    assert_stopped_quietly();
}

// After an odd number of frames the next marker is 0xFA: the silence that is
// put in front after a seek, and behind the last frame, has to lead on to it.
// tearDown() counts the markers that do not alternate.
static void test_markers_alternate_around_an_odd_number_of_frames(void)
{
    const char *path = dsd64(200002); // 100001 frames
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(path));
    fake_run(5000); // to the end without a seek
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(path));
    fake_run(100); // all of it is decoded by now
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_seek(100));
    fake_run(5000);
    logged("play: end file=");
    assert_stopped_quietly();
}

static void test_seek_while_paused_is_silent(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(dsd64(LONG_BYTES)));
    fake_run(100);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_pause());
    forget_trace();

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_seek(600));
    fake_run(100);

    TEST_ASSERT_NULL(strstr(fake_dac.trace, "unmute"));
    TEST_ASSERT_TRUE(fake_dac.muted);
    forget_trace();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_resume());
    traced("resume mute unmute ");
    fake_run(5000);
    assert_stopped_quietly();
}

static void test_seek_past_the_end_goes_on(void)
{
    queue(dsd64(LONG_BYTES));
    queue(wav(44100));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    fake_run(100);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_seek(60000));
    TEST_ASSERT_FALSE(fake_dac.dop);
    TEST_ASSERT_EQUAL_INT(44100, fake_audio.rate);
}

// Resume at boot: play, pause and seek with an output that makes no sound.
static void test_loading_into_a_silent_output_never_unmutes(void)
{
    fake_dac.silent_output = true;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(dsd64(LONG_BYTES)));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_pause());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_seek(600));
    TEST_ASSERT_NULL(strstr(fake_dac.trace, "unmute"));
    TEST_ASSERT_TRUE(fake_dac.muted);

    fake_dac.silent_output = false; // the real one is back
    forget_trace();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_resume());
    traced("resume mute unmute ");
    TEST_ASSERT_FALSE(fake_dac.muted);
}

static void test_shutdown_pauses_muted(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(dsd64(LONG_BYTES)));
    fake_run(300);
    const aka_player_cmd_t command = {.op = AKA_PLAYER_OP_SHUTDOWN};
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_port_call(&command));
    TEST_ASSERT_TRUE(fake_audio.paused);
    TEST_ASSERT_TRUE(fake_dac.muted);
}

// ---------------- when something fails ----------------

static void test_a_dac_that_cannot_enter_dop_gets_no_frames(void)
{
    fake_dac.dop_on_fails = 100;

    TEST_ASSERT_NOT_EQUAL(ESP_OK, aka_player_play(dsd64(SHORT_BYTES)));

    logged("play: error file=");
    TEST_ASSERT_EQUAL_UINT32(0, fake_audio.written);
    TEST_ASSERT_NULL(strstr(fake_dac.trace, "unmute"));
    assert_stopped_quietly();
}

static void test_the_queue_goes_past_a_dsd_file_that_fails(void)
{
    fake_dac.dop_on_fails = 3; // all the tries of one switch
    queue(dsd64(SHORT_BYTES));
    queue(wav(44100));

    (void)aka_player_play_queue();
    fake_run(5000);

    logged("play: queue end\n");
    TEST_ASSERT_EQUAL_UINT32(PCM_FRAMES, fake_audio.written);
}

static void test_a_start_that_cannot_unmute_stops(void)
{
    fake_dac.unmute_fails = true;

    TEST_ASSERT_NOT_EQUAL(ESP_OK, aka_player_play(dsd64(SHORT_BYTES)));

    TEST_ASSERT_FALSE(fake_audio.open);
    TEST_ASSERT_FALSE(fake_dac.dop);
    // The fake engine unmuted when its output started; closing mutes again.
    TEST_ASSERT_TRUE(fake_dac.muted);
}

static void test_no_pcm_while_dop_cannot_be_switched_off(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(dsd64(LONG_BYTES)));
    fake_run(300);
    fake_dac.dop_off_fails = 100;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_stop());
    TEST_ASSERT_TRUE(fake_dac.dop);
    TEST_ASSERT_TRUE(fake_dac.muted);
    const uint64_t written = fake_audio.written;

    TEST_ASSERT_NOT_EQUAL(ESP_OK, aka_player_play(wav(44100)));

    logged("play: dac still in dop\n");
    TEST_ASSERT_EQUAL_UINT64(written, fake_audio.written);
    TEST_ASSERT_FALSE(fake_audio.open);
    TEST_ASSERT_TRUE(fake_dac.muted);

    fake_dac.dop_off_fails = 0; // the DAC answers again
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(wav(44100)));
    TEST_ASSERT_FALSE(fake_dac.dop);
    fake_run(5000);
}

static void test_dsd_is_refused_while_another_stream_is_open(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_audio_open(192000, 24, AKA_AUDIO_CHANNELS, 0));
    forget_trace();

    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_ALLOWED, aka_player_play(dsd64(SHORT_BYTES)));

    logged("play: audio is busy\n");
    TEST_ASSERT_EQUAL_STRING("", fake_dac.trace); // the DAC is left alone
    TEST_ASSERT_TRUE(fake_audio.open);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_audio_close());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_dsd_file_goes_out_as_dop);
    RUN_TEST(test_dsd128_has_its_own_rate);
    RUN_TEST(test_the_transform_never_sees_dsd);
    RUN_TEST(test_the_queue_switches_between_pcm_and_dsd);
    RUN_TEST(test_nothing_joins_a_dsd_stream);
    RUN_TEST(test_next_and_prev_between_dsd_and_pcm);
    RUN_TEST(test_stop);
    RUN_TEST(test_pause_and_resume);
    RUN_TEST(test_a_resume_that_fails_stays_paused_and_silent);
    RUN_TEST(test_stop_while_paused);
    RUN_TEST(test_skipping_while_paused_stays_paused);
    RUN_TEST(test_seek);
    RUN_TEST(test_markers_alternate_around_an_odd_number_of_frames);
    RUN_TEST(test_seek_while_paused_is_silent);
    RUN_TEST(test_seek_past_the_end_goes_on);
    RUN_TEST(test_loading_into_a_silent_output_never_unmutes);
    RUN_TEST(test_shutdown_pauses_muted);
    RUN_TEST(test_a_dac_that_cannot_enter_dop_gets_no_frames);
    RUN_TEST(test_the_queue_goes_past_a_dsd_file_that_fails);
    RUN_TEST(test_a_start_that_cannot_unmute_stops);
    RUN_TEST(test_no_pcm_while_dop_cannot_be_switched_off);
    RUN_TEST(test_dsd_is_refused_while_another_stream_is_open);
    return UNITY_END();
}
