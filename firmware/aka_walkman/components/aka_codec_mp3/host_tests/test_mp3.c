// The MP3 decoder, on streams of silent frames built byte by byte.
#include <string.h>

#include "aka_mp3_frame.h"
#include "audio_files.h"
#include "host_log.h"
#include "unity.h"

#define FRAME_BYTES 417 // 128 kbit/s at 44.1 kHz, no padding
#define SPF 1152
#define STEREO 0x00
#define MONO 0xc0
#define XING_AT (4 + 32) // MPEG-1 stereo

static blob_t blob;
static int32_t pcm[100 * SPF * 2]; // more than the longest stream built here

void setUp(void)
{
    blob.len = 0;
    aka_host_log_reset();
}

void tearDown(void) {}

// A frame of zeros behind its header decodes to silence.
static void put_frames(int count, uint8_t mode)
{
    const uint8_t header[] = {0xff, 0xfb, 0x90, mode};
    static const uint8_t body[FRAME_BYTES - sizeof(header)];
    for (int i = 0; i < count; i++) {
        put(&blob, header, sizeof(header));
        put(&blob, body, sizeof(body));
    }
}

static void put_info_frame(uint32_t frames, unsigned delay, unsigned padding)
{
    uint8_t frame[FRAME_BYTES] = {0xff, 0xfb, 0x90, STEREO};
    uint8_t *tag = frame + XING_AT;
    memcpy(tag, "Info", 4);
    tag[7] = 1; // flags: the frame count is there
    tag[11] = (uint8_t)frames;
    uint8_t *lame = tag + 12;
    memcpy(lame, "LAME3.100", 9);
    lame[21] = (uint8_t)(delay >> 4);
    lame[22] = (uint8_t)((delay & 0x0f) << 4 | padding >> 8);
    lame[23] = (uint8_t)padding;
    put(&blob, frame, sizeof(frame));
}

// An ID3v2 tag with `size` bytes of body, which look like frame starts.
static void put_id3v2(uint32_t size)
{
    const uint8_t header[] = {'I', 'D', '3', 4, 0, 0, 0, 0, (uint8_t)(size >> 7),
                              (uint8_t)(size & 0x7f)};
    put(&blob, header, sizeof(header));
    for (uint32_t i = 0; i < size; i++) {
        put(&blob, "\xff", 1);
    }
}

static aka_codec_t *open_blob(void)
{
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("t.mp3", &blob), &codec));
    return codec;
}

static size_t decode(aka_codec_t *codec, esp_err_t *err)
{
    return read_all(codec, pcm, sizeof(pcm) / sizeof(pcm[0]) / 2, err);
}

// Opens the blob and expects it to decode to `frames` with `expected` at the end.
static void check_decodes(size_t frames, esp_err_t expected)
{
    esp_err_t err = ESP_FAIL;
    aka_codec_t *codec = open_blob();
    TEST_ASSERT_EQUAL_size_t(frames, decode(codec, &err));
    TEST_ASSERT_EQUAL_INT(expected, err);
    aka_codec_close(codec);
}

static void test_header_lengths(void)
{
    aka_mp3_header_t header;

    // MPEG-1 320k at 32 kHz padded, MPEG-2 64k at 22.05k, MPEG-2.5 8k at 8k.
    TEST_ASSERT_TRUE(aka_mp3_parse_header((const uint8_t[]){0xff, 0xfb, 0xea, 0}, &header));
    TEST_ASSERT_EQUAL_UINT16(AKA_MP3_FRAME_BYTES_MAX, header.frame_bytes);
    TEST_ASSERT_TRUE(aka_mp3_parse_header((const uint8_t[]){0xff, 0xf3, 0x80, 0xc0}, &header));
    TEST_ASSERT_EQUAL_UINT32(22050, header.sample_rate);
    TEST_ASSERT_EQUAL_UINT16(576, header.samples);
    TEST_ASSERT_EQUAL_UINT16(208, header.frame_bytes);
    TEST_ASSERT_EQUAL_UINT8(1, header.channels);
    TEST_ASSERT_TRUE(aka_mp3_parse_header((const uint8_t[]){0xff, 0xe3, 0x18, 0}, &header));
    TEST_ASSERT_EQUAL_UINT32(8000, header.sample_rate);
    TEST_ASSERT_EQUAL_UINT16(72, header.frame_bytes);
    // Layer II, AAC ADTS, free format.
    TEST_ASSERT_FALSE(aka_mp3_parse_header((const uint8_t[]){0xff, 0xfd, 0x90, 0}, &header));
    TEST_ASSERT_FALSE(aka_mp3_parse_header((const uint8_t[]){0xff, 0xf1, 0x50, 0x80}, &header));
    TEST_ASSERT_FALSE(aka_mp3_parse_header((const uint8_t[]){0xff, 0xfb, 0x00, 0}, &header));
}

static void test_a_valid_file_is_recognised_by_extension_and_magic(void)
{
    put_frames(5, STEREO);
    aka_codec_t *codec = open_blob();

    TEST_ASSERT_EQUAL_UINT32(44100, aka_codec_info(codec)->sample_rate);
    TEST_ASSERT_EQUAL_UINT8(16, aka_codec_info(codec)->bit_depth);
    TEST_ASSERT_EQUAL_UINT8(2, aka_codec_info(codec)->channels);
    TEST_ASSERT_EQUAL_UINT32(0, aka_codec_info(codec)->encoder_delay);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "codec: mp3 delay=0 padding=0"));
    aka_codec_close(codec);

    TEST_ASSERT_EQUAL_INT(ESP_OK,
                          aka_codec_open_src(stream_of(&blob), "audio/mpeg", &codec));
    aka_codec_close(codec);
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "ext mismatch"));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("renamed.bin", &blob), &codec));
    aka_codec_close(codec);
}

static void expect_open_error(esp_err_t expected)
{
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(expected, aka_codec_open(save("bad.mp3", &blob), &codec));
    TEST_ASSERT_NULL(codec);
}

static void test_an_empty_file_is_an_error(void)
{
    expect_open_error(ESP_ERR_INVALID_SIZE);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "codec: error empty"));
}

static void test_random_bytes_are_unsupported(void)
{
    uint32_t state = 12345;
    for (int i = 0; i < 60000; i++) {
        state = state * 1103515245u + 12345u;
        const uint8_t byte = (uint8_t)(state >> 16);
        put(&blob, &byte, 1);
    }
    expect_open_error(ESP_ERR_NOT_SUPPORTED);

    // The same behind a frame header, so that the probe lets it through.
    memcpy(blob.data, "\xff\xfb\x90\x00", 4);
    expect_open_error(ESP_ERR_NOT_SUPPORTED);
}

static void test_a_header_cut_in_half_is_an_error(void)
{
    put(&blob, "\xff\xfb", 2);
    expect_open_error(ESP_ERR_NOT_SUPPORTED);

    blob.len = 0;
    put(&blob, "ID3\x04\x00", 5);
    expect_open_error(ESP_ERR_INVALID_SIZE);

    blob.len = 0;
    put_id3v2(100);
    blob.len -= 50;
    expect_open_error(ESP_ERR_INVALID_SIZE);
}

static void test_tags_around_the_audio_are_skipped(void)
{
    put_id3v2(300);
    put_id3v2(20);
    put_frames(4, STEREO);
    uint8_t id3v1[128] = "TAG";
    put(&blob, id3v1, sizeof(id3v1));

    check_decodes(4 * SPF, ESP_OK);
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "warn resync"));
}

static void test_junk_between_frames_is_skipped(void)
{
    put_frames(3, STEREO);
    put(&blob, "junk", 4);
    put_frames(5, STEREO);

    check_decodes(8 * SPF, ESP_OK);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "codec: warn resync bytes=4"));
}

static void test_the_tag_frame_gives_delay_and_padding_and_no_sound(void)
{
    put_info_frame(3, 576, 1234);
    put_frames(3, STEREO);
    aka_codec_t *codec = open_blob();
    esp_err_t err = ESP_FAIL;

    TEST_ASSERT_EQUAL_UINT32(576, aka_codec_info(codec)->encoder_delay);
    TEST_ASSERT_EQUAL_UINT32(1234, aka_codec_info(codec)->encoder_padding);
    TEST_ASSERT_EQUAL_UINT64(3 * SPF, aka_codec_info(codec)->total_frames);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "codec: mp3 delay=576 padding=1234"));
    TEST_ASSERT_EQUAL_size_t(3 * SPF, decode(codec, &err));
    aka_codec_close(codec);
}

static void test_mono_fills_both_channels(void)
{
    put_frames(2, MONO);
    aka_codec_t *codec = open_blob();
    esp_err_t err = ESP_FAIL;

    TEST_ASSERT_EQUAL_UINT8(2, aka_codec_info(codec)->channels);
    TEST_ASSERT_EQUAL_size_t(2 * SPF, decode(codec, &err));
    aka_codec_close(codec);
}

static void test_a_cut_stream_decodes_up_to_the_cut(void)
{
    put_frames(3, STEREO);
    blob.len -= FRAME_BYTES / 2;
    check_decodes(2 * SPF, ESP_ERR_INVALID_SIZE);

    blob.len = 0;
    put_frames(6, STEREO);
    blob.len -= FRAME_BYTES - 2; // two bytes of the last header
    check_decodes(5 * SPF, ESP_ERR_INVALID_SIZE);
}

static void check_seek(aka_codec_t *codec, uint64_t frame, uint64_t lands, size_t rest)
{
    uint64_t got = 0;
    esp_err_t err = ESP_FAIL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, frame, &got));
    TEST_ASSERT_EQUAL_UINT64(lands, got);
    TEST_ASSERT_EQUAL_size_t(rest, decode(codec, &err));
    TEST_ASSERT_EQUAL_INT(ESP_OK, err);
}

static void test_damaged_frames_end_in_an_error_that_a_seek_leaves_behind(void)
{
    put_frames(80, STEREO);
    for (int i = 0; i < 60; i++) {
        memset(blob.data + i * FRAME_BYTES + 4, 0xff, 32); // impossible side info
    }
    aka_codec_t *codec = open_blob();
    esp_err_t err = ESP_OK;

    (void)decode(codec, &err);
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, err);

    check_seek(codec, 70 * SPF, 70 * SPF, 10 * SPF); // on, past the damage
    (void)aka_codec_seek(codec, 0, &(uint64_t){0});
    (void)decode(codec, &err);
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, err);
    check_seek(codec, 65 * SPF, 65 * SPF, 15 * SPF); // and after a trip back
    aka_codec_close(codec);
}

static int (*working_read)(aka_src_t *src, void *buffer, size_t len);
static size_t readable; // bytes before the card fails

static int failing_read(aka_src_t *src, void *buffer, size_t len)
{
    return src->tell(src) >= readable ? -1 : working_read(src, buffer, len);
}

static void test_a_read_error_stays_after_a_forward_seek(void)
{
    put_frames(80, STEREO);
    aka_src_t *src = stream_of(&blob);
    working_read = src->read;
    src->read = failing_read;
    readable = 50 * FRAME_BYTES; // past the first window
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open_src(src, "mp3", &codec));
    esp_err_t err = ESP_OK;
    uint64_t got = 0;

    (void)decode(codec, &err);
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, err);
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, aka_codec_seek(codec, 70 * SPF, &got));
    TEST_ASSERT_EQUAL_size_t(0, decode(codec, &err));
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, err);
    aka_codec_close(codec);
}

static void test_seek_lands_on_the_codec_frame_before(void)
{
    put_info_frame(30, 576, 1000);
    put_frames(30, STEREO);
    aka_codec_t *codec = open_blob();

    check_seek(codec, 20 * SPF + 100, 20 * SPF, 10 * SPF); // forward
    check_seek(codec, 5 * SPF, 5 * SPF, 25 * SPF);         // back
    check_seek(codec, 0, 0, 30 * SPF);
    check_seek(codec, 1000 * SPF, 30 * SPF, 0); // past the end
    aka_codec_close(codec);
}

static void test_a_stream_that_cannot_seek_only_goes_forward(void)
{
    put_frames(20, STEREO);
    aka_codec_t *codec = NULL;
    uint64_t got = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open_src(stream_of(&blob), "mp3", &codec));

    check_seek(codec, 15 * SPF, 15 * SPF, 5 * SPF);
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, aka_codec_seek(codec, 0, &got));

    aka_codec_close(codec);
    TEST_ASSERT_EQUAL_INT(0, streams_open());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_header_lengths);
    RUN_TEST(test_a_valid_file_is_recognised_by_extension_and_magic);
    RUN_TEST(test_an_empty_file_is_an_error);
    RUN_TEST(test_random_bytes_are_unsupported);
    RUN_TEST(test_a_header_cut_in_half_is_an_error);
    RUN_TEST(test_tags_around_the_audio_are_skipped);
    RUN_TEST(test_junk_between_frames_is_skipped);
    RUN_TEST(test_the_tag_frame_gives_delay_and_padding_and_no_sound);
    RUN_TEST(test_mono_fills_both_channels);
    RUN_TEST(test_a_cut_stream_decodes_up_to_the_cut);
    RUN_TEST(test_damaged_frames_end_in_an_error_that_a_seek_leaves_behind);
    RUN_TEST(test_a_read_error_stays_after_a_forward_seek);
    RUN_TEST(test_seek_lands_on_the_codec_frame_before);
    RUN_TEST(test_a_stream_that_cannot_seek_only_goes_forward);
    return UNITY_END();
}
