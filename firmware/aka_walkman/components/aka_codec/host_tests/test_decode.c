// What the `decode` command measures.
#include <string.h>

#include "aka_decode_run.h"
#include "audio_files.h"
#include "esp_rom_crc.h"
#include "host_log.h"
#include "unity.h"

static int32_t buffer[AKA_DECODE_BUFFER_FRAMES * AKA_CODEC_CHANNELS_MAX];
static aka_decode_result_t result;

void setUp(void)
{
    aka_host_log_reset();
}

void tearDown(void) {}

static void test_crc_and_levels_of_a_square_wave(void)
{
    // Left at half scale (-6.02 dBFS), right silent.
    static const int16_t samples[] = {16384, 0, -16384, 0, 16384, 0, -16384, 0};
    static const int32_t wide[] = {0x40000000, 0, -0x40000000, 0,
                                   0x40000000, 0, -0x40000000, 0};
    static blob_t file;
    make_wav(&file, 2, 44100, 16, samples, sizeof(samples));

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_decode_run(save("s.wav", &file), AKA_DECODE_NO_SEEK,
                                                 buffer, NULL, &result));

    TEST_ASSERT_EQUAL_UINT64(4, result.frames);
    TEST_ASSERT_EQUAL_HEX32(esp_rom_crc32_le(0, (const uint8_t *)wide, sizeof(wide)),
                            result.crc32);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -6.02f, result.rms_l);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -200.0f, result.rms_r);
}

static void test_the_crc_is_zlib_s(void)
{
    TEST_ASSERT_EQUAL_HEX32(0xcbf43926, esp_rom_crc32_le(0, (const uint8_t *)"123456789", 9));
}

static void test_a_mono_file_has_the_same_level_in_both(void)
{
    static const int16_t samples[] = {16384, -16384};
    static blob_t file;
    make_wav(&file, 1, 8000, 16, samples, sizeof(samples));

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_decode_run(save("m.wav", &file), AKA_DECODE_NO_SEEK,
                                                 buffer, NULL, &result));

    TEST_ASSERT_FLOAT_WITHIN(0.01f, -6.02f, result.rms_r);
}

static void test_seek_decodes_the_rest_and_logs_where_it_landed(void)
{
    static const int16_t samples[] = {1, 2, 3, 4, 5};
    static blob_t file;
    make_wav(&file, 1, 8000, 16, samples, sizeof(samples));

    TEST_ASSERT_EQUAL_INT(ESP_OK,
                          aka_decode_run(save("k.wav", &file), 3, buffer, NULL, &result));

    TEST_ASSERT_EQUAL_UINT64(2, result.frames);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "codec: seek req=3 got=3"));
}

static void test_a_cut_file_reports_how_far_it_got(void)
{
    static blob_t file;
    make_aiff(&file, 1, 8000, 16, NULL, "abcdefgh", 8, 4);
    file.len -= 4;

    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE,
                          aka_decode_run(save("c.aiff", &file), AKA_DECODE_NO_SEEK, buffer,
                                         NULL, &result));

    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "codec: truncated frames=2"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_crc_and_levels_of_a_square_wave);
    RUN_TEST(test_the_crc_is_zlib_s);
    RUN_TEST(test_a_mono_file_has_the_same_level_in_both);
    RUN_TEST(test_seek_decodes_the_rest_and_logs_where_it_landed);
    RUN_TEST(test_a_cut_file_reports_how_far_it_got);
    return UNITY_END();
}
