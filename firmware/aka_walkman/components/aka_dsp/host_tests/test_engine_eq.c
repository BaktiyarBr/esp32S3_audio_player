// The equaliser behind the real engine: a change made while nothing sounds is
// there from the first frame, one made during sound ramps.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_dsp_priv.h"
#include "fake_port.h"
#include "fake_system.h"
#include "host_log.h"
#include "unity.h"

#define BLOCK AUDIO_BLOCK_FRAMES
#define FRAMES 9600
#define KEPT 32768

static int32_t source[FRAMES * 2];
static int32_t tapped[KEPT * 2];
static size_t tapped_frames;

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

static void tap(void *ctx, const int32_t *block, size_t n)
{
    (void)ctx;
    TEST_ASSERT_TRUE(tapped_frames + n <= KEPT);
    memcpy(&tapped[tapped_frames * 2], block, n * AUDIO_FRAME_BYTES);
    tapped_frames += n;
}

static void boot(void)
{
    fake_reset();
    fake_system_reset();
    aka_dsp_control_reset();
    aka_dsp_start(); // puts the equaliser into the engine
}

void setUp(void)
{
    boot();
    tapped_frames = 0;
    for (size_t i = 0; i < FRAMES * 2; i++) { // 16-bit samples at about -20 dBFS
        source[i] = (int32_t)((uint32_t)((i * 7919) % 6000) << 16) - (3000 << 16);
    }
}

void tearDown(void)
{
    (void)aka_audio_remove_tap(tap, NULL);
}

static uint32_t crc32_of(const void *data, size_t size)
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

// The CRC the engine logged for the stream that was closed last.
static uint32_t logged_crc(void)
{
    const char *at = strstr(aka_host_log_text(), "tap_crc32=");
    unsigned value = 0;
    TEST_ASSERT_NOT_NULL(at);
    TEST_ASSERT_EQUAL_INT(1, sscanf(at, "tap_crc32=%x", &value));
    return value;
}

// The whole track from start to end, as `play` does; returns its CRC.
static uint32_t play(int rate, int bits)
{
    aka_host_log_reset();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(rate, bits, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(source, FRAMES, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    return logged_crc();
}

static uint32_t exact(void)
{
    return crc32_of(source, sizeof(source));
}

static void test_eq_off_after_a_track_leaves_the_next_one_exact(void)
{
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_BASS);
    TEST_ASSERT_NOT_EQUAL_HEX32(exact(), play(44100, 16));
    aka_dsp_set_eq_enabled(false);
    TEST_ASSERT_EQUAL_HEX32(exact(), play(44100, 16));
    TEST_ASSERT_EQUAL_HEX32(exact(), play(44100, 16));
}

static void test_eq_on_in_silence_is_there_from_the_first_frame(void)
{
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_BASS);
    const uint32_t wanted = play(44100, 32);
    boot();
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_BASS);
    aka_dsp_set_eq_enabled(false);
    TEST_ASSERT_EQUAL_HEX32(exact(), play(44100, 32));
    aka_dsp_set_eq_enabled(true);
    TEST_ASSERT_EQUAL_HEX32(wanted, play(44100, 32));
}

// Vocal cuts the low bands: a ramp from Bass+ would be louder than Vocal.
static void test_a_preset_change_in_silence_is_there_from_the_first_frame(void)
{
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_VOCAL);
    const uint32_t wanted = play(44100, 32);
    boot();
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_BASS);
    (void)play(44100, 32);
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_VOCAL);
    TEST_ASSERT_EQUAL_HEX32(wanted, play(44100, 32));
}

// The samples after a resume are the source, under the engine's fades only.
static void test_eq_off_while_paused_is_exact_on_resume(void)
{
    const size_t fade = 44100 * AUDIO_FADE_IN_MS / 1000;
    const size_t fade_out = 44100 * AUDIO_FADE_OUT_MS / 1000; // of the close
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_BASS);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(44100, 16, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(source, FRAMES, 0));
    fake_step(4);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(true));
    const size_t at = FRAMES - audio_buffered_frames();
    aka_dsp_set_eq_enabled(false);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_add_tap(tap, NULL));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(false));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    TEST_ASSERT_EQUAL_UINT(FRAMES - at, tapped_frames);
    for (size_t i = 0; i < fade * 2; i++) {
        const int64_t wanted = (int64_t)source[at * 2 + i] * (int64_t)(i / 2) / (int64_t)fade;
        TEST_ASSERT_EQUAL_INT32((int32_t)wanted, tapped[i]);
    }
    TEST_ASSERT_EQUAL_INT32_ARRAY(&source[(at + fade) * 2], &tapped[fade * 2],
                                  (FRAMES - at - fade - fade_out) * 2);
}

// At 192 kHz the ramp takes four blocks: the track ends after one of them.
static void test_a_ramp_cut_off_by_the_end_is_over_at_the_next_start(void)
{
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_BASS);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(192000, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(source, FRAMES, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(source, FRAMES, 0)); // 100 ms: it starts
    while (audio_buffered_frames() > BLOCK) {
        fake_step(1);
    }
    aka_dsp_set_eq_enabled(false);
    fake_step(1);
    TEST_ASSERT_EQUAL_UINT(0, audio_buffered_frames());
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    TEST_ASSERT_EQUAL_HEX32(exact(), play(192000, 32));
}

static void test_a_change_during_sound_still_ramps(void)
{
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_BASS);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_add_tap(tap, NULL));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(44100, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(source, FRAMES, 0));
    fake_step(4);
    aka_dsp_set_eq_enabled(false);
    fake_step(2);
    // The first frames after the change still come through the filters.
    TEST_ASSERT_TRUE(memcmp(&source[4 * BLOCK * 2], &tapped[4 * BLOCK * 2], 64) != 0);
    TEST_ASSERT_EQUAL_INT32_ARRAY(&source[5 * BLOCK * 2], &tapped[5 * BLOCK * 2], BLOCK * 2);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
}

// A Bass+ track at 192 kHz; `next` is set after four blocks.
static void play_switching(aka_dsp_preset_t next)
{
    boot();
    tapped_frames = 0;
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_BASS);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_add_tap(tap, NULL));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(192000, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(source, FRAMES, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(source, FRAMES, 0)); // 100 ms: it starts
    fake_step(4);
    aka_dsp_set_eq_preset(next);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_remove_tap(tap, NULL));
}

// The largest difference from `other` over the left samples of `n` frames.
static int64_t apart(const int32_t *other, size_t from, size_t n)
{
    int64_t most = 0;
    for (size_t i = from; i < from + n; i++) {
        const int64_t diff = llabs((int64_t)tapped[2 * i] - other[2 * i]);
        most = diff > most ? diff : most;
    }
    return most;
}

// The first frames after the change are still those of the old preset.
static void test_a_preset_change_during_sound_still_ramps(void)
{
    static int32_t unchanged[KEPT * 2];
    play_switching(AKA_DSP_PRESET_BASS);
    memcpy(unchanged, tapped, sizeof(unchanged));
    play_switching(AKA_DSP_PRESET_VOCAL);
    const size_t at = 4 * BLOCK;
    const int64_t after_the_ramp = apart(unchanged, at + 4 * BLOCK, 4 * BLOCK);
    TEST_ASSERT_TRUE(after_the_ramp > 0);
    TEST_ASSERT_TRUE(apart(unchanged, at, 16) < after_the_ramp / 20);
}

// The CRC of a Bass+ track with a pause in it; `rg` is set during the pause.
static uint32_t play_with_a_pause(aka_dsp_rg_mode_t rg)
{
    boot();
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_BASS);
    aka_host_log_reset();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(44100, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(source, FRAMES, 0));
    fake_step(4);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(true));
    TEST_ASSERT_TRUE(audio_buffered_frames() > 0);
    aka_dsp_set_rg_mode(rg);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(false));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    return logged_crc();
}

// Without a change of the equaliser its filters carry on over a pause.
static void test_a_pause_leaves_the_filters_as_they_are(void)
{
    aka_dsp_set_eq_preset(AKA_DSP_PRESET_BASS);
    const uint32_t wanted = play(44100, 32);
    TEST_ASSERT_EQUAL_HEX32(wanted, play_with_a_pause(AKA_DSP_RG_OFF));
    TEST_ASSERT_EQUAL_HEX32(wanted, play_with_a_pause(AKA_DSP_RG_TRACK));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_eq_off_after_a_track_leaves_the_next_one_exact);
    RUN_TEST(test_eq_on_in_silence_is_there_from_the_first_frame);
    RUN_TEST(test_a_preset_change_in_silence_is_there_from_the_first_frame);
    RUN_TEST(test_eq_off_while_paused_is_exact_on_resume);
    RUN_TEST(test_a_ramp_cut_off_by_the_end_is_over_at_the_next_start);
    RUN_TEST(test_a_change_during_sound_still_ramps);
    RUN_TEST(test_a_preset_change_during_sound_still_ramps);
    RUN_TEST(test_a_pause_leaves_the_filters_as_they_are);
    return UNITY_END();
}
