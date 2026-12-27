// The decoder that AirPlay's receiver calls: packets in, 16-bit frames out.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "aka_ap_glue.h"
#include "aka_mp4.h"
#include "audio_decoder.h"
#include "unity.h"
#include "vectors.h"

#define OUT_MAX 8192 // frames
#define ALAC_FRAMES 4500 // of alac16_m4a, as in the test of aka_codec_aac

static int16_t out[OUT_MAX * 2];
static int16_t decoded[64 * 1024 * 2];
static char unsupported[64];

void aka_airplay_unsupported(const char *codec)
{
    snprintf(unsupported, sizeof(unsupported), "%s", codec);
}

void setUp(void)
{
    unsupported[0] = '\0';
}

void tearDown(void) {}

static audio_decoder_t *decoder_for(const char *codec, int frame_size)
{
    audio_decoder_config_t config = {
        .format = {.sample_rate = 44100, .channels = 2, .bits_per_sample = 16,
                   .frame_size = frame_size},
    };
    snprintf(config.format.codec, sizeof(config.format.codec), "%s", codec);
    audio_decoder_t *decoder = audio_decoder_create(&config);
    TEST_ASSERT_NOT_NULL(decoder);
    return decoder;
}

// The body of the file's "moov" box.
static const uint8_t *find_moov(const uint8_t *file, size_t len, size_t *body)
{
    for (size_t at = 0; at + 8 <= len;) {
        const size_t size = (size_t)file[at] << 24 | (size_t)file[at + 1] << 16
                            | (size_t)file[at + 2] << 8 | file[at + 3];
        if (memcmp(file + at + 4, "moov", 4) == 0) {
            *body = size - 8;
            return file + at + 8;
        }
        TEST_ASSERT_GREATER_OR_EQUAL_size_t(8, size);
        at += size;
    }
    TEST_FAIL_MESSAGE("no moov box");
    return NULL;
}

// Every packet of an MP4 file through the decoder, into `decoded`.
static size_t decode_file(audio_decoder_t *decoder, const uint8_t *file, size_t len)
{
    size_t moov_len = 0;
    const uint8_t *moov = find_moov(file, len, &moov_len);
    aka_mp4_track_t track;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_aac_mp4_parse(moov, moov_len, &track));
    aka_mp4_cursor_t cursor;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_aac_mp4_cursor_seek(&track, &cursor, 0));
    size_t total = 0;
    for (;;) {
        uint64_t offset = 0;
        uint32_t size = 0;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_aac_mp4_cursor_next(&track, &cursor, &offset, &size));
        if (size == 0) {
            return total;
        }
        audio_decode_info_t info = {0};
        const int frames = audio_decoder_decode(decoder, file + offset, size, out, OUT_MAX, &info);
        TEST_ASSERT_GREATER_THAN_INT(0, frames);
        TEST_ASSERT_EQUAL_INT(2, info.channels);
        TEST_ASSERT_TRUE(total + (size_t)frames <= sizeof(decoded) / sizeof(decoded[0]) / 2);
        memcpy(decoded + total * 2, out, (size_t)frames * 2 * sizeof(int16_t));
        total += (size_t)frames;
    }
}

static int triangle(int i, int period, int step, int peak)
{
    const int at = i % period;
    const int rising = at < period / 2 ? at : period - at;
    return rising * step - peak;
}

static void test_alac_is_bit_exact(void)
{
    audio_decoder_t *decoder = decoder_for("AppleLossless", 4096);
    TEST_ASSERT_TRUE(audio_decoder_is_alac(decoder));
    const size_t frames = decode_file(decoder, alac16_m4a, sizeof(alac16_m4a));
    TEST_ASSERT_EQUAL_size_t(ALAC_FRAMES, frames);
    for (int i = 0; i < (int)frames; i++) {
        TEST_ASSERT_EQUAL_INT16(triangle(i, 100, 320, 8000), decoded[i * 2]);
        TEST_ASSERT_EQUAL_INT16(triangle(i, 64, 250, 4000), decoded[i * 2 + 1]);
    }
    audio_decoder_destroy(decoder);
}

static void test_aac_lc_keeps_its_time_and_level(void)
{
    audio_decoder_t *decoder = decoder_for("AAC", 1024);
    TEST_ASSERT_TRUE(audio_decoder_is_aac(decoder));
    const size_t frames = decode_file(decoder, aac_lc_m4a, sizeof(aac_lc_m4a));
    TEST_ASSERT_GREATER_THAN_size_t(8 * 1024, frames);
    TEST_ASSERT_EQUAL_size_t(0, frames % 1024); // the first packet counts too
    double sum = 0.0;
    for (size_t i = 4096; i < 8192; i++) {
        sum += (double)decoded[i * 2] * decoded[i * 2];
    }
    TEST_ASSERT_TRUE(sqrt(sum / 4096.0) > 1000.0);
    audio_decoder_destroy(decoder);
}

static void test_pcm_is_big_endian(void)
{
    audio_decoder_t *decoder = decoder_for("L16", 352);
    static const uint8_t packet[] = {0x12, 0x34, 0xff, 0xfe, 0x00, 0x01, 0x80, 0x00};
    audio_decode_info_t info = {0};
    TEST_ASSERT_EQUAL_INT(2, audio_decoder_decode(decoder, packet, sizeof(packet), out, OUT_MAX,
                                                  &info));
    TEST_ASSERT_EQUAL_INT16(0x1234, out[0]);
    TEST_ASSERT_EQUAL_INT16(-2, out[1]);
    TEST_ASSERT_EQUAL_INT16(1, out[2]);
    TEST_ASSERT_EQUAL_INT16(INT16_MIN, out[3]);
    TEST_ASSERT_EQUAL_INT(1, audio_decoder_decode(decoder, packet, sizeof(packet), out, 1, &info));
    audio_decoder_destroy(decoder);
}

static void check_unsupported(const char *codec, int frame_size)
{
    audio_decoder_t *decoder = decoder_for(codec, frame_size);
    TEST_ASSERT_EQUAL_STRING(codec, unsupported);
    static const uint8_t packet[16];
    TEST_ASSERT_EQUAL_INT(-1, audio_decoder_decode(decoder, packet, sizeof(packet), out, OUT_MAX,
                                                   NULL));
    audio_decoder_destroy(decoder);
}

static void test_other_codecs_are_reported_and_silent(void)
{
    check_unsupported("OPUS", 480);
    check_unsupported("AAC", 480); // AAC-ELD: short frames
    check_unsupported("AC-3", 1536);
}

static void test_damaged_packets_do_not_stop_the_decoder(void)
{
    uint8_t noise[600];
    for (size_t i = 0; i < sizeof(noise); i++) {
        noise[i] = (uint8_t)(i * 151 + 7);
    }
    static const char *const codecs[] = {"AppleLossless", "AAC"};
    for (size_t c = 0; c < 2; c++) {
        audio_decoder_t *decoder = decoder_for(codecs[c], c == 0 ? 4096 : 1024);
        for (size_t len = 1; len < sizeof(noise); len += 13) {
            const int frames = audio_decoder_decode(decoder, noise, len, out, OUT_MAX, NULL);
            TEST_ASSERT_TRUE(frames == -1 || (frames >= 0 && frames <= OUT_MAX));
        }
        if (c == 0) {
            TEST_ASSERT_EQUAL_size_t(ALAC_FRAMES,
                                     decode_file(decoder, alac16_m4a, sizeof(alac16_m4a)));
        }
        audio_decoder_destroy(decoder);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_alac_is_bit_exact);
    RUN_TEST(test_aac_lc_keeps_its_time_and_level);
    RUN_TEST(test_pcm_is_big_endian);
    RUN_TEST(test_other_codecs_are_reported_and_silent);
    RUN_TEST(test_damaged_packets_do_not_stop_the_decoder);
    return UNITY_END();
}
