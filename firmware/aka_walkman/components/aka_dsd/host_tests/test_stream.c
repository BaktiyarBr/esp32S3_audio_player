// Parsing and DoP packing.
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "aka_codec.h"
#include "aka_dsd_priv.h"
#include "dsd_files.h"
#include "host_log.h"
#include "unity.h"

#define DSD64 AKA_DSD_RATE_64
#define DSD128 AKA_DSD_RATE_128
#define DSD256 (2u * AKA_DSD_RATE_128)
#define BYTES 10000 // per channel: more than two DSF blocks
#define FRAMES (BYTES / 2)

typedef void (*writer_t)(char path[DSD_PATH_MAX], const dsd_spec_t *spec);

static char path[DSD_PATH_MAX];
static aka_src_t *src;
static aka_dsd_stream_t *stream;
static const char *why;
static int32_t frames[(FRAMES + 16) * 2];

void setUp(void)
{
    aka_host_log_reset();
    src = NULL;
    stream = NULL;
    why = NULL;
}

static void close_all(void)
{
    if (stream != NULL) {
        aka_dsd_stream_close(stream);
        stream = NULL;
    }
    if (src != NULL) {
        src->close(src);
        src = NULL;
    }
    unlink(path);
}

void tearDown(void)
{
    close_all();
}

static esp_err_t open_path(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_src_file_open(path, &src));
    return aka_dsd_stream_open(src, &stream, &why);
}

static void open_file(writer_t write, const dsd_spec_t spec)
{
    write(path, &spec);
    TEST_ASSERT_EQUAL(ESP_OK, open_path());
}

// Frame `frame` of the file, handed out as the `sent`-th of the stream.
static int32_t expected_word(size_t sent, size_t frame, int channel)
{
    const uint32_t marker = sent % 2 == 0 ? 0x05 : 0xFA;
    const uint8_t first = 2 * frame < BYTES ? dsd_sound(channel, 2 * frame) : 0x69;
    const uint8_t second = 2 * frame + 1 < BYTES ? dsd_sound(channel, 2 * frame + 1) : 0x69;
    return (int32_t)(marker << 24 | (uint32_t)first << 16 | (uint32_t)second << 8);
}

static void check_sent(const int32_t *got, size_t sent, size_t first, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        TEST_ASSERT_EQUAL_HEX32(expected_word(sent + i, first + i, 0), got[2 * i]);
        TEST_ASSERT_EQUAL_HEX32(expected_word(sent + i, first + i, 1), got[2 * i + 1]);
    }
}

// As read from the start of the file, without a seek.
static void check_words(const int32_t *got, size_t first, size_t count)
{
    check_sent(got, first, first, count);
}

static size_t read_frames(size_t max, esp_err_t expected)
{
    size_t got = 0;
    TEST_ASSERT_EQUAL(expected, aka_dsd_stream_read(stream, frames, max, &got));
    return got;
}

static void check_format(writer_t write, aka_dsd_format_t format, uint32_t rate,
                         uint32_t carrier)
{
    open_file(write, (dsd_spec_t){.rate = rate, .channels = 2, .bytes = BYTES});
    const aka_dsd_info_t *info = aka_dsd_stream_info(stream);
    TEST_ASSERT_EQUAL(format, info->format);
    TEST_ASSERT_EQUAL_UINT32(rate, info->dsd_rate);
    TEST_ASSERT_EQUAL_UINT8(2, info->channels);
    TEST_ASSERT_EQUAL_UINT64((uint64_t)BYTES * 8, info->sample_frames);
    TEST_ASSERT_FALSE(info->truncated);
    TEST_ASSERT_EQUAL_UINT32(carrier, aka_dsd_carrier_rate(info));
    TEST_ASSERT_EQUAL_UINT64(FRAMES, aka_dsd_total_frames(info));
    close_all();
}

static void test_parses_dsf_and_dff(void)
{
    check_format(dsd_write_dsf, AKA_DSD_DSF, DSD64, 176400);
    check_format(dsd_write_dff, AKA_DSD_DFF, DSD64, 176400);
    check_format(dsd_write_dsf, AKA_DSD_DSF, DSD128, 352800);
    check_format(dsd_write_dff, AKA_DSD_DFF, DSD128, 352800);
}

// The first 1000 words and the rest, in pieces that cross the block groups.
static void check_packing(writer_t write)
{
    open_file(write, (dsd_spec_t){.rate = DSD64, .channels = 2, .bytes = BYTES});
    TEST_ASSERT_EQUAL(500, read_frames(500, ESP_OK)); // 1000 words
    check_words(frames, 0, 500);
    TEST_ASSERT_TRUE(aka_dsd_markers_ok(frames, 500));
    size_t done = 500;
    for (size_t got = 1; got > 0; done += got) {
        got = read_frames(1023, ESP_OK);
        check_words(frames, done, got);
    }
    TEST_ASSERT_EQUAL(FRAMES, done);
    close_all();
}

static void test_packs_dop_words(void)
{
    check_packing(dsd_write_dsf); // least significant bit first in the file
    check_packing(dsd_write_dff);
}

static void test_odd_byte_count_is_padded_with_silence(void)
{
    open_file(dsd_write_dff, (dsd_spec_t){.rate = DSD64, .channels = 2, .bytes = 5});
    TEST_ASSERT_EQUAL(3, read_frames(16, ESP_OK));
    TEST_ASSERT_EQUAL_HEX8(dsd_sound(0, 4), (frames[4] >> 16) & 0xFF);
    TEST_ASSERT_EQUAL_HEX8(0x69, (frames[4] >> 8) & 0xFF);
}

static void test_truncated_file_plays_what_it_holds(void)
{
    const dsd_spec_t spec = {.rate = DSD64, .channels = 2, .bytes = BYTES};
    dsd_write_dsf(path, &spec);
    dsd_truncate(path, 92 + 8192 + 4096 + 100); // one pair of blocks and 100 bytes
    TEST_ASSERT_EQUAL(ESP_OK, open_path());
    TEST_ASSERT_TRUE(aka_dsd_stream_info(stream)->truncated);
    TEST_ASSERT_EQUAL_UINT64((4096 + 100) * 8,
                             aka_dsd_stream_info(stream)->sample_frames);
    const size_t got = read_frames(FRAMES, ESP_OK);
    TEST_ASSERT_EQUAL((4096 + 100) / 2, got);
    check_words(frames, 0, got);
    TEST_ASSERT_EQUAL(0, read_frames(FRAMES, ESP_ERR_INVALID_SIZE));
}

static void test_seek(void)
{
    open_file(dsd_write_dsf, (dsd_spec_t){.rate = DSD64, .channels = 2, .bytes = BYTES});
    uint64_t at = 0;
    TEST_ASSERT_EQUAL(ESP_OK, aka_dsd_stream_seek(stream, 3001, &at));
    TEST_ASSERT_EQUAL_UINT64(3001, at);
    TEST_ASSERT_EQUAL(101, read_frames(101, ESP_OK));
    check_sent(frames, 0, 3001, 101);
    // An odd number of frames so far: the next marker is still the other one.
    TEST_ASSERT_EQUAL(ESP_OK, aka_dsd_stream_seek(stream, 8, &at));
    TEST_ASSERT_EQUAL(100, read_frames(100, ESP_OK));
    check_sent(frames, 101, 8, 100);
    TEST_ASSERT_EQUAL(ESP_OK, aka_dsd_stream_seek(stream, UINT64_MAX, &at));
    TEST_ASSERT_EQUAL_UINT64(FRAMES, at);
    TEST_ASSERT_EQUAL(0, read_frames(100, ESP_OK));
}

static void check_refused(writer_t write, const dsd_spec_t spec, const char *reason)
{
    write(path, &spec);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_SUPPORTED, open_path());
    TEST_ASSERT_EQUAL_STRING(reason, why);
    char line[64];
    snprintf(line, sizeof(line), "E dsd: %s", reason);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), line));
    TEST_ASSERT_NULL(stream);
    close_all();
}

static void test_refuses_dsd256(void)
{
    const dsd_spec_t spec = {.rate = DSD256, .channels = 2, .bytes = 64};
    check_refused(dsd_write_dsf, spec, "unsupported rate");
    check_refused(dsd_write_dff, spec, "unsupported rate");
}

static void test_refuses_dst(void)
{
    const dsd_spec_t spec = {
        .rate = DSD64, .channels = 2, .bytes = 64, .compression = "DST "};
    check_refused(dsd_write_dff, spec, "DST unsupported");
}

static void test_refuses_other_channel_counts(void)
{
    for (uint32_t channels = 1; channels <= 5; channels += 2) {
        const dsd_spec_t spec = {.rate = DSD64, .channels = channels, .bytes = 64};
        check_refused(dsd_write_dsf, spec, "unsupported channels");
        check_refused(dsd_write_dff, spec, "unsupported channels");
    }
}

static void check_no_reason(const void *data, size_t len, esp_err_t expected)
{
    dsd_write_bytes(path, data, len);
    TEST_ASSERT_EQUAL(expected, open_path());
    TEST_ASSERT_NULL(why);
    close_all();
}

static void test_refuses_other_files(void)
{
    static const uint8_t noise[128] = {'f', 'L', 'a', 'C'};
    check_no_reason(noise, sizeof(noise), ESP_ERR_NOT_SUPPORTED);
    check_no_reason("DSD \x1c", 5, ESP_ERR_INVALID_SIZE);
    check_no_reason("FRM8\0\0", 6, ESP_ERR_INVALID_SIZE);
    check_no_reason("", 0, ESP_ERR_INVALID_SIZE);
}

static void test_is_a_decoder(void)
{
    const dsd_spec_t spec = {.rate = DSD128, .channels = 2, .bytes = BYTES};
    dsd_write_dff(path, &spec);
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, aka_codec_open(path, &codec));
    const aka_codec_info_t *info = aka_codec_info(codec);
    TEST_ASSERT_EQUAL_UINT32(352800, info->sample_rate);
    TEST_ASSERT_EQUAL_UINT8(AKA_DSD_SOURCE_BITS, info->bit_depth);
    TEST_ASSERT_EQUAL_UINT8(2, info->channels);
    TEST_ASSERT_EQUAL_UINT64(FRAMES, info->total_frames);
    size_t got = 0;
    TEST_ASSERT_EQUAL(ESP_OK, aka_codec_read(codec, frames, FRAMES + 16, &got));
    TEST_ASSERT_EQUAL(FRAMES, got);
    check_words(frames, 0, got);
    aka_codec_close(codec);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_parses_dsf_and_dff);
    RUN_TEST(test_packs_dop_words);
    RUN_TEST(test_odd_byte_count_is_padded_with_silence);
    RUN_TEST(test_truncated_file_plays_what_it_holds);
    RUN_TEST(test_seek);
    RUN_TEST(test_refuses_dsd256);
    RUN_TEST(test_refuses_dst);
    RUN_TEST(test_refuses_other_channel_counts);
    RUN_TEST(test_refuses_other_files);
    RUN_TEST(test_is_a_decoder);
    return UNITY_END();
}
