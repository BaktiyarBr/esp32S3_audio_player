// The AIFF decoder: sample formats, AIFC kinds and broken files.
#include <string.h>

#include "audio_files.h"
#include "unity.h"

#define MAX_FRAMES 64

static blob_t file;
static int32_t out[MAX_FRAMES * 2];
static aka_codec_info_t info;

void setUp(void) {}
void tearDown(void) {}

static size_t decode(esp_err_t expected_end)
{
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("t.aiff", &file), &codec));
    info = *aka_codec_info(codec);
    esp_err_t err = ESP_FAIL;
    const size_t frames = read_all(codec, out, MAX_FRAMES, &err);
    TEST_ASSERT_EQUAL_INT(expected_end, err);
    aka_codec_close(codec);
    return frames;
}

static esp_err_t open_error(void)
{
    aka_codec_t *codec = NULL;
    esp_err_t err = aka_codec_open(save("t.aiff", &file), &codec);
    TEST_ASSERT_NULL(codec);
    return err;
}

static void test_big_endian_of_every_width(void)
{
    const uint8_t bytes[] = {0x81, 0x22, 0x33, 0x44};
    const int bits[] = {8, 16, 24, 32};
    const uint32_t expected[] = {0x81000000, 0x81220000, 0x81223300, 0x81223344};

    for (size_t i = 0; i < 4; i++) {
        make_aiff(&file, 1, 44100, bits[i], NULL, bytes, bits[i] / 8, 1);

        TEST_ASSERT_EQUAL_size_t(1, decode(ESP_OK));
        TEST_ASSERT_EQUAL_HEX32(expected[i], (uint32_t)out[0]);
        TEST_ASSERT_EQUAL_UINT8(bits[i], info.bit_depth);
        TEST_ASSERT_EQUAL_UINT32(44100, info.sample_rate);
    }
}

static void test_aifc_none_is_big_endian_and_sowt_little(void)
{
    const uint8_t bytes[] = {0x12, 0x34, 0x56, 0x78};

    make_aiff(&file, 2, 96000, 16, "NONE", bytes, sizeof(bytes), 1);
    TEST_ASSERT_EQUAL_size_t(1, decode(ESP_OK));
    TEST_ASSERT_EQUAL_HEX32(0x12340000, (uint32_t)out[0]);
    TEST_ASSERT_EQUAL_UINT32(96000, info.sample_rate);

    make_aiff(&file, 2, 192000, 16, "sowt", bytes, sizeof(bytes), 1);
    TEST_ASSERT_EQUAL_size_t(1, decode(ESP_OK));
    TEST_ASSERT_EQUAL_HEX32(0x34120000, (uint32_t)out[0]);
    TEST_ASSERT_EQUAL_HEX32(0x78560000, (uint32_t)out[1]);
}

static void test_compressed_aifc_is_unsupported(void)
{
    make_aiff(&file, 1, 8000, 16, "ima4", "ab", 2, 1);

    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, open_error());
}

static void test_the_frame_count_limits_the_data(void)
{
    make_aiff(&file, 1, 8000, 16, NULL, "abcdef", 6, 2);

    TEST_ASSERT_EQUAL_size_t(2, decode(ESP_OK));
    TEST_ASSERT_EQUAL_UINT64(2, info.total_frames);
}

static void test_missing_samples_end_as_truncated(void)
{
    make_aiff(&file, 1, 8000, 16, NULL, "abcdefgh", 8, 4);
    file.len -= 4;

    TEST_ASSERT_EQUAL_size_t(2, decode(ESP_ERR_INVALID_SIZE));
}

static void test_a_stream_that_ends_early_is_truncated(void)
{
    make_aiff(&file, 1, 8000, 16, NULL, "abcdefgh", 8, 4);
    file.len -= 4;
    aka_codec_t *codec = NULL;
    esp_err_t err = ESP_OK;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open_src(stream_of(&file), "aiff", &codec));

    TEST_ASSERT_EQUAL_size_t(2, read_all(codec, out, MAX_FRAMES, &err));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, err);
    aka_codec_close(codec);
}

static void test_a_file_cut_in_its_header_is_truncated(void)
{
    make_aiff(&file, 1, 8000, 16, NULL, "ab", 2, 1);
    const size_t header = file.len - 2;

    for (file.len = 1; file.len < header; file.len++) {
        TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, open_error());
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_big_endian_of_every_width);
    RUN_TEST(test_aifc_none_is_big_endian_and_sowt_little);
    RUN_TEST(test_compressed_aifc_is_unsupported);
    RUN_TEST(test_the_frame_count_limits_the_data);
    RUN_TEST(test_missing_samples_end_as_truncated);
    RUN_TEST(test_a_stream_that_ends_early_is_truncated);
    RUN_TEST(test_a_file_cut_in_its_header_is_truncated);
    return UNITY_END();
}
