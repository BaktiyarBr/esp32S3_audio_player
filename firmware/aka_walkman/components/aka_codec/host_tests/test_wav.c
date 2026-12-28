// The WAV decoder: sample formats, chunk layout, broken files and seeking.
#include <string.h>

#include "audio_files.h"
#include "unity.h"

#define MAX_FRAMES 256

static blob_t file;
static int32_t out[MAX_FRAMES * 2];
static aka_codec_info_t info;

void setUp(void) {}
void tearDown(void) {}

// Opens the blob as a file, reads it all and returns the frame count.
static size_t decode(void)
{
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("t.wav", &file), &codec));
    info = *aka_codec_info(codec);
    esp_err_t err = ESP_FAIL;
    const size_t frames = read_all(codec, out, MAX_FRAMES, &err);
    TEST_ASSERT_EQUAL_INT(ESP_OK, err);
    aka_codec_close(codec);
    return frames;
}

static esp_err_t open_error(void)
{
    aka_codec_t *codec = NULL;
    esp_err_t err = aka_codec_open(save("t.wav", &file), &codec);
    TEST_ASSERT_NULL(codec);
    return err;
}

static void test_8_bit_is_unsigned(void)
{
    const uint8_t samples[] = {0x00, 0x80, 0xff, 0x81};
    make_wav(&file, 1, 8000, 8, samples, sizeof(samples));
    const int32_t expected[] = {INT32_MIN, 0, 0x7f000000, 0x01000000};

    TEST_ASSERT_EQUAL_size_t(4, decode());
    TEST_ASSERT_EQUAL_INT32_ARRAY(expected, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, info.channels);
    TEST_ASSERT_EQUAL_UINT8(8, info.bit_depth);
}

static void test_16_bit_stereo(void)
{
    const uint8_t samples[] = {0x34, 0x12, 0xff, 0xff, 0x00, 0x80, 0xff, 0x7f};
    make_wav(&file, 2, 44100, 16, samples, sizeof(samples));
    const int32_t expected[] = {0x12340000, -65536, INT32_MIN, 0x7fff0000};

    TEST_ASSERT_EQUAL_size_t(2, decode());
    TEST_ASSERT_EQUAL_INT32_ARRAY(expected, out, 4);
    TEST_ASSERT_EQUAL_UINT32(44100, info.sample_rate);
    TEST_ASSERT_EQUAL_UINT64(2, info.total_frames);
}

static void test_24_bit_of_every_length(void)
{
    static uint8_t samples[23 * 3];
    for (size_t i = 0; i < sizeof(samples); i++) {
        samples[i] = (uint8_t)(i * 37 + 11);
    }
    for (size_t count = 1; count <= 23; count++) {
        make_wav(&file, 1, 96000, 24, samples, count * 3);

        TEST_ASSERT_EQUAL_size_t(count, decode());
        for (size_t i = 0; i < count; i++) {
            const uint8_t *in = samples + i * 3;
            const uint32_t expected = (uint32_t)in[0] << 8 | (uint32_t)in[1] << 16
                                      | (uint32_t)in[2] << 24;
            TEST_ASSERT_EQUAL_HEX32(expected, (uint32_t)out[i]);
        }
    }
}

static void test_32_bit(void)
{
    const uint8_t samples[] = {0x78, 0x56, 0x34, 0x12, 0x00, 0x00, 0x00, 0x80};
    make_wav(&file, 2, 192000, 32, samples, sizeof(samples));
    const int32_t expected[] = {0x12345678, INT32_MIN};

    TEST_ASSERT_EQUAL_size_t(1, decode());
    TEST_ASSERT_EQUAL_INT32_ARRAY(expected, out, 2);
}

// An extensible header of `tag`, with `valid` of `bits` used, around `data`.
static void make_extensible(int tag, int bits, int valid, const void *data, size_t len)
{
    static blob_t fmt;
    fmt.len = 0;
    put_le(&fmt, 0xfffe, 2);
    put_le(&fmt, 1, 2);
    put_le(&fmt, 48000, 4);
    put_le(&fmt, 48000 * bits / 8, 4);
    put_le(&fmt, bits / 8, 2);
    put_le(&fmt, bits, 2);
    put_le(&fmt, 22, 2);
    put_le(&fmt, valid, 2);
    put_le(&fmt, 4, 4);
    put_le(&fmt, tag, 2);
    put(&fmt, "\0\0\0\0\x10\0\x80\0\0\xaa\0\x38\x9b\x71", 14);
    file.len = 0;
    put(&file, "RIFF\0\0\0\0WAVE", 12);
    put_chunk_le(&file, "fmt ", fmt.data, fmt.len, (uint32_t)fmt.len);
    put_chunk_le(&file, "data", data, len, (uint32_t)len);
}

static void test_float_is_converted_and_clipped(void)
{
    const float samples[] = {0.5f, -0.25f, 1.5f, -1.0f};
    make_extensible(3, 32, 32, samples, sizeof(samples));
    const int32_t expected[] = {0x40000000, -0x20000000, INT32_MAX, INT32_MIN};

    TEST_ASSERT_EQUAL_size_t(4, decode());
    TEST_ASSERT_EQUAL_INT32_ARRAY(expected, out, 4);
}

static void test_extensible_reports_the_valid_bits(void)
{
    const uint8_t samples[] = {0x00, 0x56, 0x34, 0x12};
    make_extensible(1, 32, 24, samples, sizeof(samples));

    TEST_ASSERT_EQUAL_size_t(1, decode());
    TEST_ASSERT_EQUAL_HEX32(0x12345600, (uint32_t)out[0]);
    TEST_ASSERT_EQUAL_UINT8(24, info.bit_depth);
}

static const uint8_t two_samples[] = {0x01, 0x00, 0x02, 0x00};

static void make_chunks(bool data_first, uint32_t data_size)
{
    static blob_t canonical;
    make_wav(&canonical, 1, 8000, 16, two_samples, sizeof(two_samples));
    const uint8_t *fmt = canonical.data + 12;
    file.len = 0;
    put(&file, "RIFF\0\0\0\0WAVE", 12);
    put_chunk_le(&file, "JUNK", "odd", 3, 3); // followed by a pad byte
    if (data_first) {
        put_chunk_le(&file, "data", two_samples, sizeof(two_samples), data_size);
        put_chunk_le(&file, "LIST", "x", 1, 1);
        put(&file, fmt, 24);
    } else {
        put(&file, fmt, 24);
        put_chunk_le(&file, "LIST", "x", 1, 1);
        put_chunk_le(&file, "data", two_samples, sizeof(two_samples), data_size);
    }
}

static void test_chunks_in_any_order_with_pad_bytes(void)
{
    for (int data_first = 0; data_first <= 1; data_first++) {
        make_chunks(data_first, sizeof(two_samples));

        TEST_ASSERT_EQUAL_size_t(2, decode());
        TEST_ASSERT_EQUAL_HEX32(0x00020000, (uint32_t)out[1]);
    }
}

static void test_data_before_fmt_needs_a_seekable_source(void)
{
    make_chunks(true, sizeof(two_samples));
    aka_codec_t *codec = NULL;

    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED,
                          aka_codec_open_src(stream_of(&file), "wav", &codec));
    TEST_ASSERT_EQUAL_INT(0, streams_open());
}

static void test_a_data_size_of_zero_or_too_much_reads_the_file(void)
{
    const uint32_t sizes[] = {0, 1000, UINT32_MAX};

    for (size_t i = 0; i < 3; i++) {
        make_chunks(false, sizes[i]);

        TEST_ASSERT_EQUAL_size_t(2, decode());
        TEST_ASSERT_EQUAL_UINT64(2, info.total_frames);
    }
}

static void test_a_stream_of_unknown_length_reads_to_its_end(void)
{
    const uint32_t sizes[] = {0, 1000, UINT32_MAX};

    for (size_t i = 0; i < 3; i++) {
        make_chunks(false, sizes[i]);
        aka_codec_t *codec = NULL;
        esp_err_t err = ESP_FAIL;

        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open_src(stream_of(&file), "wav", &codec));
        TEST_ASSERT_EQUAL_size_t(2, read_all(codec, out, MAX_FRAMES, &err));
        TEST_ASSERT_EQUAL_INT(ESP_OK, err);
        aka_codec_close(codec);
    }
}

static void test_a_file_cut_anywhere_in_its_header_is_truncated(void)
{
    make_wav(&file, 2, 44100, 16, two_samples, sizeof(two_samples));
    const size_t header = file.len - sizeof(two_samples);

    for (file.len = 1; file.len < header; file.len++) {
        TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, open_error());
    }
}

static void test_other_encodings_are_unsupported(void)
{
    make_extensible(2, 16, 16, two_samples, sizeof(two_samples)); // ADPCM
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, open_error());
    make_wav(&file, 1, 8000, 12, two_samples, sizeof(two_samples));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, open_error());
    make_wav(&file, 0, 8000, 16, two_samples, sizeof(two_samples));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, open_error());
}

static void test_more_than_two_channels_keeps_the_first_two(void)
{
    static uint8_t samples[100 * 6 * 3];
    for (size_t i = 0; i < sizeof(samples); i++) {
        samples[i] = (uint8_t)(i * 13 + 1);
    }
    make_wav(&file, 6, 48000, 24, samples, sizeof(samples));

    TEST_ASSERT_EQUAL_size_t(100, decode());
    TEST_ASSERT_EQUAL_UINT8(2, info.channels);
    for (size_t i = 0; i < 100 * 2; i++) {
        const uint8_t *in = samples + i / 2 * 18 + i % 2 * 3;
        const uint32_t expected = (uint32_t)in[0] << 8 | (uint32_t)in[1] << 16
                                  | (uint32_t)in[2] << 24;
        TEST_ASSERT_EQUAL_HEX32(expected, (uint32_t)out[i]);
    }
}

static void test_seek_moves_to_the_frame_and_stops_at_the_end(void)
{
    const uint8_t samples[] = {1, 0, 2, 0, 3, 0, 4, 0};
    make_wav(&file, 1, 8000, 16, samples, sizeof(samples));
    aka_codec_t *codec = NULL;
    uint64_t at = 0;
    esp_err_t err = ESP_FAIL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("t.wav", &file), &codec));

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, 2, &at));
    TEST_ASSERT_EQUAL_size_t(2, read_all(codec, out, MAX_FRAMES, &err));
    TEST_ASSERT_EQUAL_HEX32(0x00030000, (uint32_t)out[0]);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, 99, &at));
    TEST_ASSERT_EQUAL_UINT64(4, at);
    TEST_ASSERT_EQUAL_size_t(0, read_all(codec, out, MAX_FRAMES, &err));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, 0, &at));
    TEST_ASSERT_EQUAL_size_t(4, read_all(codec, out, MAX_FRAMES, &err));
    aka_codec_close(codec);
}

static void test_a_stream_can_only_seek_forward(void)
{
    const uint8_t samples[] = {1, 0, 2, 0, 3, 0, 4, 0};
    make_wav(&file, 1, 8000, 16, samples, sizeof(samples));
    aka_codec_t *codec = NULL;
    uint64_t at = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open_src(stream_of(&file), "wav", &codec));

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, 3, &at));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, aka_codec_seek(codec, 1, &at));
    aka_codec_close(codec);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_8_bit_is_unsigned);
    RUN_TEST(test_16_bit_stereo);
    RUN_TEST(test_24_bit_of_every_length);
    RUN_TEST(test_32_bit);
    RUN_TEST(test_float_is_converted_and_clipped);
    RUN_TEST(test_extensible_reports_the_valid_bits);
    RUN_TEST(test_chunks_in_any_order_with_pad_bytes);
    RUN_TEST(test_data_before_fmt_needs_a_seekable_source);
    RUN_TEST(test_a_data_size_of_zero_or_too_much_reads_the_file);
    RUN_TEST(test_a_stream_of_unknown_length_reads_to_its_end);
    RUN_TEST(test_a_file_cut_anywhere_in_its_header_is_truncated);
    RUN_TEST(test_other_encodings_are_unsupported);
    RUN_TEST(test_more_than_two_channels_keeps_the_first_two);
    RUN_TEST(test_seek_moves_to_the_frame_and_stops_at_the_end);
    RUN_TEST(test_a_stream_can_only_seek_forward);
    return UNITY_END();
}
