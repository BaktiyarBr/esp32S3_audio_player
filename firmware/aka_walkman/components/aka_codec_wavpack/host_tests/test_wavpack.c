// The WavPack decoder: bit exactness, seeking, downmix and broken input. The
// fixtures were encoded with `wavpack --blocksize=1024` from sample() below.
#include <stdlib.h>
#include <string.h>

#define NO_TAGS // as the library is built
#include "audio_files.h"
#include "host_log.h"
#include "libwavpack/wavpack_local.h"
#include "unity.h"

#define MAX_FRAMES 16384
#define FRAMES 12000 // in stereo16.wv
#define SHORT_FRAMES 2000 // in the others

static blob_t file;
static int32_t out[MAX_FRAMES * 2];
static aka_codec_info_t info;

void setUp(void)
{
    aka_host_log_reset();
}

void tearDown(void) {}

static int32_t sample(size_t frame, int channel)
{
    return (int32_t)((frame * (size_t)(37 + 16 * channel)) % (size_t)(2001 + 500 * channel))
           - (1000 + 250 * channel);
}

static void load(const char *name)
{
    char path[512];
    const char *slash = strrchr(__FILE__, '/');
    snprintf(path, sizeof(path), "%.*s/fixtures/%s", (int)(slash - __FILE__), __FILE__, name);
    FILE *from = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL_MESSAGE(from, path);
    file.len = fread(file.data, 1, sizeof(file.data), from);
    TEST_ASSERT_TRUE(feof(from));
    fclose(from);
}

static size_t decode(esp_err_t expected_end)
{
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("t.wv", &file), &codec));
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
    esp_err_t err = aka_codec_open(save("t.wv", &file), &codec);
    TEST_ASSERT_NULL(codec);
    return err;
}

static void check_stereo(size_t first_out, size_t first_frame, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        TEST_ASSERT_EQUAL_INT32(sample(first_frame + i, 0) * 65536, out[2 * (first_out + i)]);
        TEST_ASSERT_EQUAL_INT32(sample(first_frame + i, 1) * 65536, out[2 * (first_out + i) + 1]);
    }
}

static void test_known_by_extension_and_magic(void)
{
    load("stereo16.wv");

    TEST_ASSERT_EQUAL_size_t(FRAMES, decode(ESP_OK));
    TEST_ASSERT_EQUAL_UINT32(44100, info.sample_rate);
    TEST_ASSERT_EQUAL_UINT8(16, info.bit_depth);
    TEST_ASSERT_EQUAL_UINT8(2, info.channels);
    TEST_ASSERT_EQUAL_UINT64(FRAMES, info.total_frames);
    check_stereo(0, 0, FRAMES);
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "ext mismatch"));
}

static void test_known_by_magic_under_another_name(void)
{
    load("mono24.wv");
    aka_codec_t *codec = NULL;

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("t.bin", &file), &codec));
    aka_codec_close(codec);
}

static void test_mono_plays_on_both_channels(void)
{
    load("mono24.wv");

    TEST_ASSERT_EQUAL_size_t(SHORT_FRAMES, decode(ESP_OK));
    TEST_ASSERT_EQUAL_UINT8(24, info.bit_depth);
    TEST_ASSERT_EQUAL_UINT8(2, info.channels);
    for (size_t i = 0; i < SHORT_FRAMES; i++) {
        TEST_ASSERT_EQUAL_INT32(sample(i, 0) * 65536, out[2 * i]);
        TEST_ASSERT_EQUAL_INT32(out[2 * i], out[2 * i + 1]);
    }
}

static void test_float_samples_are_scaled(void)
{
    load("float32.wv");

    TEST_ASSERT_EQUAL_size_t(SHORT_FRAMES, decode(ESP_OK));
    for (size_t i = 0; i < SHORT_FRAMES; i++) {
        TEST_ASSERT_EQUAL_INT32(sample(i, 0) * (1 << 20), out[2 * i]);
    }
}

static void test_more_than_two_channels_play_the_first_pair(void)
{
    load("quad16.wv");

    TEST_ASSERT_EQUAL_size_t(SHORT_FRAMES, decode(ESP_OK));
    check_stereo(0, 0, SHORT_FRAMES);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "warn downmix"));
}

#define HEADER_BYTES 32

// The first block's checksum item becomes padding, so that the block can be
// changed.
static void drop_block_checksum(void)
{
    const size_t end = 8 + (size_t)(file.data[4] | file.data[5] << 8);
    for (size_t at = HEADER_BYTES; at < end;) {
        const uint8_t id = file.data[at];
        size_t words = file.data[at + 1];
        size_t head = 2;
        if ((id & ID_LARGE) != 0) {
            words |= (size_t)file.data[at + 2] << 8 | (size_t)file.data[at + 3] << 16;
            head = 4;
        }
        if ((id & ID_UNIQUE) == ID_BLOCK_CHECKSUM) {
            file.data[at] = (uint8_t)((id & ~ID_UNIQUE) | ID_DUMMY);
        }
        at += head + 2 * words;
    }
    file.data[27] &= (uint8_t)~(HAS_CHECKSUM >> 24);
}

// The library would then write every named channel into a two channel buffer.
static void test_more_channels_than_the_blocks_hold_is_unsupported(void)
{
    load("stereo16.wv");
    drop_block_checksum();
    const uint8_t six_channels[] = {ID_CHANNEL_INFO, 1, 6, 0x3f};
    memmove(file.data + HEADER_BYTES + sizeof(six_channels), file.data + HEADER_BYTES,
            file.len - HEADER_BYTES);
    memcpy(file.data + HEADER_BYTES, six_channels, sizeof(six_channels));
    file.len += sizeof(six_channels);
    file.data[4] = (uint8_t)(file.data[4] + sizeof(six_channels));
    file.data[5] = (uint8_t)(file.data[5] + (file.data[4] < sizeof(six_channels) ? 1 : 0));

    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, open_error());
}

// The first block of a file that starts in silence is tiny; a later one is not.
static void test_block_buffer_is_reserved_for_the_whole_file(void)
{
    static WavpackContext context;
    const WavpackHeader header = {.block_samples = 48000, .flags = 1}; // 16 bit stereo
    const uint32_t raw = 48000 * 2 * 2;

    aka_wv_reserve(&context, &header);
    const unsigned char *reserved = aka_wv_block(&context, 40);

    TEST_ASSERT_TRUE(context.aka_block_bytes >= raw);
    TEST_ASSERT_EQUAL_PTR(reserved, aka_wv_block(&context, raw));
    free(context.aka_block);
}

// A block of metadata only may come before the audio and get a small buffer.
static void test_block_buffer_grows_to_the_reservation_after_metadata(void)
{
    static WavpackContext context;
    const WavpackHeader header = {.block_samples = 24000, .flags = 1}; // 16 bit stereo
    const uint32_t raw = 24000 * 2 * 2;

    aka_wv_block(&context, 40);
    aka_wv_reserve(&context, &header);
    const uint32_t reserved = context.aka_block_bytes;

    TEST_ASSERT_TRUE(reserved >= raw);
    free(context.aka_block);
}

static void test_seek_is_sample_exact(void)
{
    load("stereo16.wv");
    const uint64_t targets[] = {5000, 1, 0, FRAMES - 1, FRAMES, FRAMES + 100, 1024};
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("t.wv", &file), &codec));

    for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++) {
        const uint64_t expected = targets[i] < FRAMES ? targets[i] : FRAMES;
        uint64_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, targets[i], &got));
        TEST_ASSERT_EQUAL_UINT64(expected, got);
        esp_err_t err = ESP_FAIL;
        const size_t frames = read_all(codec, out, MAX_FRAMES, &err);
        TEST_ASSERT_EQUAL_INT(ESP_OK, err);
        TEST_ASSERT_EQUAL_size_t(FRAMES - expected, frames);
        check_stereo(0, expected, frames);
    }
    aka_codec_close(codec);
}

static void test_stream_that_cannot_seek_decodes(void)
{
    load("stereo16.wv");
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open_src(stream_of(&file), "wv", &codec));
    esp_err_t err = ESP_FAIL;
    uint64_t got = 0;

    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, aka_codec_seek(codec, 10, &got));
    TEST_ASSERT_EQUAL_size_t(FRAMES, read_all(codec, out, MAX_FRAMES, &err));
    TEST_ASSERT_EQUAL_INT(ESP_OK, err);
    check_stereo(0, 0, FRAMES);
    aka_codec_close(codec);
    TEST_ASSERT_EQUAL_INT(0, streams_open());
}

static void test_cut_file_decodes_up_to_the_cut(void)
{
    load("stereo16.wv");
    file.len /= 2;

    const size_t frames = decode(ESP_ERR_INVALID_SIZE);

    TEST_ASSERT_TRUE(frames > 0 && frames < FRAMES);
    check_stereo(0, 0, frames);
}

static void test_empty_random_and_half_a_header_are_errors(void)
{
    file.len = 0;
    TEST_ASSERT_NOT_EQUAL(ESP_OK, open_error());

    srand(1);
    file.len = 4096;
    for (size_t i = 0; i < file.len; i++) {
        file.data[i] = (uint8_t)rand();
    }
    TEST_ASSERT_NOT_EQUAL(ESP_OK, open_error());
    memcpy(file.data, "wvpk", 4); // the magic, then noise
    TEST_ASSERT_NOT_EQUAL(ESP_OK, open_error());

    load("stereo16.wv");
    file.len = 16; // half of a block header
    TEST_ASSERT_NOT_EQUAL(ESP_OK, open_error());
}

// Damage anywhere must end in an error or in audio, never in a crash or a hang.
static void test_damaged_bytes_never_crash(void)
{
    load("stereo16.wv");
    static blob_t good;
    good = file;
    srand(2);

    for (int round = 0; round < 200; round++) {
        file = good;
        for (int i = 0; i < 1 + round % 8; i++) {
            file.data[(size_t)rand() % (round % 2 ? file.len : 64)] ^= (uint8_t)(1 + rand() % 255);
        }
        aka_codec_t *codec = NULL;
        if (aka_codec_open(save("t.wv", &file), &codec) != ESP_OK) {
            continue;
        }
        for (int chunk = 0; chunk < 64; chunk++) {
            size_t got = 0;
            if (aka_codec_read(codec, out, 1024, &got) != ESP_OK || got == 0) {
                break;
            }
        }
        uint64_t at = 0;
        size_t got = 0;
        aka_codec_seek(codec, 7000, &at);
        aka_codec_read(codec, out, 1024, &got);
        aka_codec_close(codec);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_known_by_extension_and_magic);
    RUN_TEST(test_known_by_magic_under_another_name);
    RUN_TEST(test_mono_plays_on_both_channels);
    RUN_TEST(test_float_samples_are_scaled);
    RUN_TEST(test_more_than_two_channels_play_the_first_pair);
    RUN_TEST(test_more_channels_than_the_blocks_hold_is_unsupported);
    RUN_TEST(test_block_buffer_is_reserved_for_the_whole_file);
    RUN_TEST(test_block_buffer_grows_to_the_reservation_after_metadata);
    RUN_TEST(test_seek_is_sample_exact);
    RUN_TEST(test_stream_that_cannot_seek_decodes);
    RUN_TEST(test_cut_file_decodes_up_to_the_cut);
    RUN_TEST(test_empty_random_and_half_a_header_are_errors);
    RUN_TEST(test_damaged_bytes_never_crash);
    return UNITY_END();
}
