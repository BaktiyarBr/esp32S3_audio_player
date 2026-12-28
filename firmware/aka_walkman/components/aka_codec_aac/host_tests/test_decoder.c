// The registered decoder, through aka_codec: recognition, ALAC bit for bit, AAC
// levels and timing, seeking, and input that is empty or cut off.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "aka_codec.h"
#include "host_log.h"
#include "mem_src.h"
#include "unity.h"
#include "vectors.h"

#define ALAC_FRAMES 4500
#define ALAC_PACKET 4096
#define NOISE_FRAMES 300
#define MAX_FRAMES 30000
#define AAC_PACKET 1024

static int32_t out[MAX_FRAMES * 2];
static int32_t again[MAX_FRAMES * 2];

void setUp(void)
{
    aka_host_log_reset();
}

void tearDown(void) {}

static bool logged(const char *text)
{
    return strstr(aka_host_log_text(), text) != NULL;
}

static aka_codec_t *opened(const uint8_t *data, size_t len, const char *hint)
{
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open_src(memory(data, len, true), hint, &codec));
    return codec;
}

// Reads to the end in pieces; returns the frames and, in *err, the last result.
static size_t read_all(aka_codec_t *codec, int32_t *frames, esp_err_t *err)
{
    size_t total = 0;
    for (;;) {
        size_t got = 0;
        TEST_ASSERT_TRUE(total + 1000 <= MAX_FRAMES);
        *err = aka_codec_read(codec, frames + total * 2, 1000, &got);
        total += got;
        if (*err != ESP_OK || got == 0) {
            return total;
        }
    }
}

static size_t decode(const uint8_t *data, size_t len, const char *hint, aka_codec_info_t *info)
{
    aka_codec_t *codec = opened(data, len, hint);
    *info = *aka_codec_info(codec);
    esp_err_t err = ESP_FAIL;
    const size_t frames = read_all(codec, out, &err);
    TEST_ASSERT_EQUAL_INT(ESP_OK, err);
    aka_codec_close(codec);
    return frames;
}

// The signals of support/make_vectors.py.
static int triangle(int i, int period, int step, int offset)
{
    const int x = i % period;
    return (x < period - x ? x : period - x) * step - offset;
}

static int left16(int i)
{
    return triangle(i, 100, 320, 8000);
}

static int right16(int i)
{
    return triangle(i, 64, 250, 4000);
}

static int32_t aligned(int sample, int bits)
{
    return (int32_t)((uint32_t)sample << (32 - bits));
}

static void assert_alac16(const int32_t *frames, size_t count, int first)
{
    for (size_t i = 0; i < count; i++) {
        TEST_ASSERT_EQUAL_INT32(aligned(left16(first + (int)i), 16), frames[i * 2]);
        TEST_ASSERT_EQUAL_INT32(aligned(right16(first + (int)i), 16), frames[i * 2 + 1]);
    }
}

static double level_db(const int32_t *frames, size_t from, size_t to, unsigned channel)
{
    double sum = 0.0;
    for (size_t i = from; i < to; i++) {
        const double sample = frames[i * 2 + channel] / 2147483648.0;
        sum += sample * sample;
    }
    return 10.0 * log10(sum / (double)(to - from));
}

static void test_valid_streams_are_recognised_by_extension_and_magic(void)
{
    static const struct {
        const uint8_t *data;
        size_t len;
        const char *hints[3];
    } streams[] = {
        {alac16_m4a, sizeof(alac16_m4a), {"m4a", "audio/mp4", "M4B"}},
        {aac_lc_aac, sizeof(aac_lc_aac), {"aac", "audio/aac", "mp4"}},
    };
    for (size_t s = 0; s < sizeof(streams) / sizeof(streams[0]); s++) {
        for (size_t h = 0; h < 3; h++) {
            aka_codec_close(opened(streams[s].data, streams[s].len, streams[s].hints[h]));
        }
        aka_codec_close(opened(streams[s].data, streams[s].len, NULL)); // magic alone
        TEST_ASSERT_FALSE(logged("ext mismatch"));
        aka_codec_close(opened(streams[s].data, streams[s].len, "wav")); // wrong name
        TEST_ASSERT_TRUE(logged("ext mismatch"));
        aka_host_log_reset();
    }
}

static void test_alac_16_bit_is_bit_exact(void)
{
    aka_codec_info_t info;
    TEST_ASSERT_EQUAL_size_t(ALAC_FRAMES, decode(alac16_m4a, sizeof(alac16_m4a), "m4a", &info));
    TEST_ASSERT_EQUAL_UINT32(44100, info.sample_rate);
    TEST_ASSERT_EQUAL_UINT8(16, info.bit_depth);
    TEST_ASSERT_EQUAL_UINT8(2, info.channels);
    TEST_ASSERT_EQUAL_UINT64(ALAC_FRAMES, info.total_frames);
    assert_alac16(out, ALAC_FRAMES, 0);
}

static void test_alac_24_bit_is_bit_exact(void)
{
    aka_codec_info_t info;
    TEST_ASSERT_EQUAL_size_t(ALAC_FRAMES, decode(alac24_m4a, sizeof(alac24_m4a), "m4a", &info));
    TEST_ASSERT_EQUAL_UINT8(24, info.bit_depth);
    for (int i = 0; i < ALAC_FRAMES; i++) {
        TEST_ASSERT_EQUAL_INT32(aligned(left16(i) * 256 + i % 7, 24), out[i * 2]);
        TEST_ASSERT_EQUAL_INT32(aligned(right16(i) * 256 + 255 - i % 5, 24), out[i * 2 + 1]);
    }
}

// Noise does not compress, so ffmpeg stores it as plain samples.
static void test_alac_uncompressed_frames(void)
{
    aka_codec_info_t info;
    TEST_ASSERT_EQUAL_size_t(NOISE_FRAMES,
                             decode(alac_noise_m4a, sizeof(alac_noise_m4a), "m4a", &info));
    uint32_t state = 1;
    for (int i = 0; i < NOISE_FRAMES * 2; i++) {
        state = state * 1103515245u + 12345u;
        TEST_ASSERT_EQUAL_INT32((int32_t)(state & 0xffff0000u), out[i]);
    }
}

static void test_a_mono_file_is_duplicated(void)
{
    aka_codec_info_t info;
    TEST_ASSERT_EQUAL_size_t(ALAC_FRAMES,
                             decode(alac_mono_m4a, sizeof(alac_mono_m4a), "m4a", &info));
    TEST_ASSERT_EQUAL_UINT8(2, info.channels);
    for (int i = 0; i < ALAC_FRAMES; i++) {
        TEST_ASSERT_EQUAL_INT32(aligned(left16(i), 16), out[i * 2]);
        TEST_ASSERT_EQUAL_INT32(out[i * 2], out[i * 2 + 1]);
    }
    TEST_ASSERT_FALSE(logged("downmix"));
}

static void test_more_than_two_channels_keep_the_front_pair(void)
{
    aka_codec_info_t info;
    TEST_ASSERT_EQUAL_size_t(ALAC_FRAMES, decode(alac_3ch_m4a, sizeof(alac_3ch_m4a), "m4a", &info));
    TEST_ASSERT_TRUE(logged("warn downmix"));
    assert_alac16(out, ALAC_FRAMES, 0);
}

// 7.1 starts with the centre and the inner front pair.
static void test_eight_channels_keep_the_outer_front_pair(void)
{
    aka_codec_info_t info;
    TEST_ASSERT_EQUAL_size_t(ALAC_FRAMES, decode(alac_8ch_m4a, sizeof(alac_8ch_m4a), "m4a", &info));
    TEST_ASSERT_TRUE(logged("warn downmix"));
    assert_alac16(out, ALAC_FRAMES, 0);
}

static void test_alac_seeks_to_the_exact_frame(void)
{
    static const struct {
        uint64_t frame;
        uint64_t got;
    } seeks[] = {{4200, 4200},
                 {100, 100},
                 {ALAC_PACKET, ALAC_PACKET},
                 {0, 0},
                 {ALAC_PACKET - 1, ALAC_PACKET - 1},
                 {ALAC_FRAMES, ALAC_FRAMES},
                 {1000000, ALAC_FRAMES}};
    aka_codec_t *codec = opened(alac16_m4a, sizeof(alac16_m4a), "m4a");
    for (size_t i = 0; i < sizeof(seeks) / sizeof(seeks[0]); i++) {
        uint64_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, seeks[i].frame, &got));
        TEST_ASSERT_EQUAL_UINT64(seeks[i].got, got);
        esp_err_t err = ESP_FAIL;
        const size_t frames = read_all(codec, out, &err);
        TEST_ASSERT_EQUAL_INT(ESP_OK, err);
        TEST_ASSERT_EQUAL_size_t(ALAC_FRAMES - got, frames);
        assert_alac16(out, frames, (int)got);
    }
    aka_codec_close(codec);
}

// 0.25 s of a 1000 Hz and a 1500 Hz sine at -6 and -12 dBFS.
static void test_aac_levels_length_and_encoder_delay(void)
{
    aka_codec_info_t info;
    const size_t frames = decode(aac_lc_m4a, sizeof(aac_lc_m4a), "m4a", &info);
    TEST_ASSERT_EQUAL_UINT32(44100, info.sample_rate);
    TEST_ASSERT_EQUAL_UINT8(16, info.bit_depth);
    TEST_ASSERT_EQUAL_UINT8(2, info.channels);
    TEST_ASSERT_EQUAL_UINT64(info.total_frames, frames);
    TEST_ASSERT_UINT32_WITHIN(2112, 11025, (uint32_t)frames);
    // The edit list's priming is the packet that FAAD2 gives nothing for, and
    // its length tells the padding.
    TEST_ASSERT_EQUAL_UINT32(0, info.encoder_delay);
    TEST_ASSERT_EQUAL_UINT32(frames - 11025, info.encoder_padding);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, -9.03f, (float)level_db(out, 2000, 9000, 0));
    TEST_ASSERT_FLOAT_WITHIN(0.5f, -15.05f, (float)level_db(out, 2000, 9000, 1));
}

static void test_adts_stream_of_unknown_length(void)
{
    aka_codec_info_t info;
    const size_t frames = decode(aac_lc_aac, sizeof(aac_lc_aac), "aac", &info);
    TEST_ASSERT_EQUAL_UINT64(0, info.total_frames);
    TEST_ASSERT_UINT32_WITHIN(2112, 11025, (uint32_t)frames);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, -9.03f, (float)level_db(out, 2000, 9000, 0));
}

static void test_he_aac_plays_at_the_doubled_rate(void)
{
    static const struct {
        const uint8_t *data;
        size_t len;
    } streams[] = {{he_v1_aac, sizeof(he_v1_aac)}, {he_v2_aac, sizeof(he_v2_aac)}};
    for (size_t s = 0; s < 2; s++) {
        aka_codec_info_t info;
        const size_t frames = decode(streams[s].data, streams[s].len, "aac", &info);
        TEST_ASSERT_EQUAL_UINT32(44100, info.sample_rate);
        TEST_ASSERT_UINT32_WITHIN(8192, 22050, (uint32_t)frames);
        TEST_ASSERT_FLOAT_WITHIN(1.0f, -9.03f, (float)level_db(out, 8000, 20000, 0));
        TEST_ASSERT_FLOAT_WITHIN(1.0f, -15.05f, (float)level_db(out, 8000, 20000, 1));
    }
}

static void test_a_low_rate_without_sbr_keeps_its_rate(void)
{
    aka_codec_info_t info;
    const size_t frames = decode(aac_low_m4a, sizeof(aac_low_m4a), "m4a", &info);
    TEST_ASSERT_EQUAL_UINT32(22050, info.sample_rate);
    TEST_ASSERT_UINT32_WITHIN(2112, 5512, (uint32_t)frames);
}

static void test_aac_seeks_to_the_frame_boundary_below(void)
{
    static const struct {
        const uint8_t *data;
        size_t len;
        const char *hint;
    } streams[] = {{aac_lc_m4a, sizeof(aac_lc_m4a), "m4a"},
                   {aac_lc_aac, sizeof(aac_lc_aac), "aac"}};
    static const uint64_t seeks[] = {5000, 0, 1023, 8192};
    for (size_t s = 0; s < 2; s++) {
        aka_codec_info_t info;
        const size_t length = decode(streams[s].data, streams[s].len, streams[s].hint, &info);
        aka_codec_t *codec = opened(streams[s].data, streams[s].len, streams[s].hint);
        for (size_t i = 0; i < sizeof(seeks) / sizeof(seeks[0]); i++) {
            uint64_t got = 0;
            TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, seeks[i], &got));
            TEST_ASSERT_EQUAL_UINT64(seeks[i] / AAC_PACKET * AAC_PACKET, got);
            esp_err_t err = ESP_FAIL;
            const size_t frames = read_all(codec, again, &err);
            TEST_ASSERT_EQUAL_INT(ESP_OK, err);
            TEST_ASSERT_EQUAL_size_t(length - got, frames);
            // The same audio as without the jump, after the one frame of preroll.
            TEST_ASSERT_FLOAT_WITHIN(0.1f, (float)level_db(out, (size_t)got, length, 0),
                                     (float)level_db(again, 0, frames, 0));
        }
        uint64_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, 1000000, &got));
        TEST_ASSERT_EQUAL_UINT64(length, got);
        esp_err_t err = ESP_FAIL;
        TEST_ASSERT_EQUAL_size_t(0, read_all(codec, again, &err));
        TEST_ASSERT_EQUAL_INT(ESP_OK, err);
        aka_codec_close(codec);
    }
}

static void test_a_stream_that_cannot_seek(void)
{
    static const struct {
        const uint8_t *data;
        size_t len;
        const char *hint;
    } streams[] = {{alac16_m4a, sizeof(alac16_m4a), "audio/mp4"},
                   {aac_lc_aac, sizeof(aac_lc_aac), "audio/aac"},
                   {aac_low_m4a, sizeof(aac_low_m4a), "audio/mp4"}};
    for (size_t s = 0; s < 3; s++) {
        aka_codec_info_t info;
        const size_t length = decode(streams[s].data, streams[s].len, streams[s].hint, &info);
        aka_codec_t *codec = NULL;
        aka_src_t *src = memory(streams[s].data, streams[s].len, false);
        const esp_err_t opened_as = aka_codec_open_src(src, streams[s].hint, &codec);
        if (s == 2) { // the moov box comes after the media data
            TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, opened_as);
            continue;
        }
        TEST_ASSERT_EQUAL_INT(ESP_OK, opened_as);
        esp_err_t err = ESP_FAIL;
        TEST_ASSERT_EQUAL_size_t(length, read_all(codec, again, &err));
        TEST_ASSERT_EQUAL_INT(ESP_OK, err);
        TEST_ASSERT_EQUAL_MEMORY(out, again, length * 2 * sizeof(int32_t));
        uint64_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, aka_codec_seek(codec, 100, &got));
        aka_codec_close(codec);
    }
}

static void test_a_truncated_stream_plays_up_to_the_cut(void)
{
    static const struct {
        const uint8_t *data;
        size_t len;
        const char *hint;
    } streams[] = {{alac16_m4a, sizeof(alac16_m4a), "m4a"},
                   {aac_lc_m4a, sizeof(aac_lc_m4a), "m4a"},
                   {aac_lc_aac, sizeof(aac_lc_aac), "aac"}};
    for (size_t s = 0; s < 3; s++) {
        aka_codec_t *codec = opened(streams[s].data, streams[s].len - 100, streams[s].hint);
        esp_err_t err = ESP_OK;
        const size_t frames = read_all(codec, out, &err);
        TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, err);
        TEST_ASSERT_TRUE(frames >= AAC_PACKET);
        aka_codec_close(codec);
    }
}

static esp_err_t open_result(const uint8_t *data, size_t len, const char *hint)
{
    aka_codec_t *codec = NULL;
    const esp_err_t err = aka_codec_open_src(memory(data, len, true), hint, &codec);
    aka_codec_close(codec);
    return err;
}

static void test_empty_random_and_halved_headers_are_errors(void)
{
    static uint8_t noise[4096];
    srand(1);
    for (size_t i = 0; i < sizeof(noise); i++) {
        noise[i] = (uint8_t)rand();
    }
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, open_result(noise, 0, "m4a"));
    TEST_ASSERT_TRUE(logged("error empty"));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, open_result(noise, sizeof(noise), "m4a"));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, open_result(noise, sizeof(noise), "aac"));
    // Half of the boxes before the media data; half of an ADTS header.
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, open_result(alac16_m4a, 300, "m4a"));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, open_result(aac_lc_m4a, 20, "m4a"));
    TEST_ASSERT_NOT_EQUAL(ESP_OK, open_result(aac_lc_aac, 3, "aac"));
    TEST_ASSERT_NOT_EQUAL(ESP_OK, open_result(aac_lc_aac, 20, "aac"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_valid_streams_are_recognised_by_extension_and_magic);
    RUN_TEST(test_alac_16_bit_is_bit_exact);
    RUN_TEST(test_alac_24_bit_is_bit_exact);
    RUN_TEST(test_alac_uncompressed_frames);
    RUN_TEST(test_a_mono_file_is_duplicated);
    RUN_TEST(test_more_than_two_channels_keep_the_front_pair);
    RUN_TEST(test_eight_channels_keep_the_outer_front_pair);
    RUN_TEST(test_alac_seeks_to_the_exact_frame);
    RUN_TEST(test_aac_levels_length_and_encoder_delay);
    RUN_TEST(test_adts_stream_of_unknown_length);
    RUN_TEST(test_he_aac_plays_at_the_doubled_rate);
    RUN_TEST(test_a_low_rate_without_sbr_keeps_its_rate);
    RUN_TEST(test_aac_seeks_to_the_frame_boundary_below);
    RUN_TEST(test_a_stream_that_cannot_seek);
    RUN_TEST(test_a_truncated_stream_plays_up_to_the_cut);
    RUN_TEST(test_empty_random_and_halved_headers_are_errors);
    return UNITY_END();
}
