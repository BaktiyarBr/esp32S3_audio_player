// The Monkey's Audio decoder: headers, frames, seeking and broken input. There
// is no encoder to make fixtures with, so the files are built here: frames
// flagged as silence, which need no coded data.
#include <stdlib.h>
#include <string.h>

#include "audio_files.h"
#include "esp_rom_crc.h"
#include "unity.h"

#define VERSION 3990
#define DESCRIPTOR_BYTES 52
#define HEADER_BYTES 24
#define BLOCKS_PER_FRAME 3000
#define FINAL_BLOCKS 1000
#define FRAMES 3
#define TOTAL ((FRAMES - 1) * BLOCKS_PER_FRAME + FINAL_BLOCKS)
#define MAX_FRAMES 8192
#define FRAME_BYTES 16 // checksum, flags and the range decoder's first word
#define FIRST_FRAME (DESCRIPTOR_BYTES + HEADER_BYTES + FRAMES * 4)
#define STEREO_SILENCE 3
#define FLAGS_FOLLOW 0x80000000u

static blob_t file;
static int32_t out[MAX_FRAMES * 2];
static aka_codec_info_t info;

void setUp(void) {}
void tearDown(void) {}

// The coded data is 32-bit words, read highest byte first.
static void put_frame(uint32_t blocks, int channels, int bits)
{
    static uint8_t silence[BLOCKS_PER_FRAME * 6 * 3]; // 6 channels at most
    const uint32_t len = blocks * (uint32_t)(channels * bits / 8);
    memset(silence, bits == 8 ? 0x80 : 0, len); // as the WAV file would hold it
    put_le(&file, FLAGS_FOLLOW | esp_rom_crc32_le(0, silence, len) >> 1, 4);
    put_le(&file, STEREO_SILENCE, 4);
    put_le(&file, 0, 4);
    put_le(&file, 0, 4);
}

static void make_ape(int channels, int bits, int compression)
{
    file.len = 0;
    put(&file, "MAC ", 4);
    put_le(&file, VERSION, 2);
    put_le(&file, 0, 2);
    put_le(&file, DESCRIPTOR_BYTES, 4);
    put_le(&file, HEADER_BYTES, 4);
    put_le(&file, FRAMES * 4, 4); // seek table
    put_le(&file, 0, 4);          // stored WAV header
    for (size_t i = file.len; i < DESCRIPTOR_BYTES; i += 4) {
        put_le(&file, 0, 4);
    }
    put_le(&file, (uint32_t)compression, 2);
    put_le(&file, 0, 2);
    put_le(&file, BLOCKS_PER_FRAME, 4);
    put_le(&file, FINAL_BLOCKS, 4);
    put_le(&file, FRAMES, 4);
    put_le(&file, (uint32_t)bits, 2);
    put_le(&file, (uint32_t)channels, 2);
    put_le(&file, 44100, 4);
    for (int frame = 0; frame < FRAMES; frame++) {
        put_le(&file, FIRST_FRAME + (uint32_t)frame * FRAME_BYTES, 4);
    }
    TEST_ASSERT_EQUAL_size_t(FIRST_FRAME, file.len);
    for (int frame = 0; frame < FRAMES; frame++) {
        put_frame(frame == FRAMES - 1 ? FINAL_BLOCKS : BLOCKS_PER_FRAME, channels, bits);
    }
}

static size_t decode(esp_err_t expected_end)
{
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("t.ape", &file), &codec));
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
    esp_err_t err = aka_codec_open(save("t.ape", &file), &codec);
    TEST_ASSERT_NULL(codec);
    return err;
}

static void test_known_by_extension_and_magic(void)
{
    make_ape(2, 16, 2000);
    memset(out, 0x55, sizeof(out));

    TEST_ASSERT_EQUAL_size_t(TOTAL, decode(ESP_OK));
    TEST_ASSERT_EQUAL_UINT32(44100, info.sample_rate);
    TEST_ASSERT_EQUAL_UINT8(16, info.bit_depth);
    TEST_ASSERT_EQUAL_UINT8(2, info.channels);
    TEST_ASSERT_EQUAL_UINT64(TOTAL, info.total_frames);
    TEST_ASSERT_EACH_EQUAL_INT32(0, out, TOTAL * 2);
}

static void test_every_level_and_width(void)
{
    const int levels[] = {1000, 2000, 3000, 4000, 5000};
    const int bits[] = {8, 16, 24};
    for (size_t level = 0; level < 5; level++) {
        make_ape(2, bits[level % 3], levels[level]);
        TEST_ASSERT_EQUAL_size_t(TOTAL, decode(ESP_OK));
        TEST_ASSERT_EQUAL_UINT8(bits[level % 3], info.bit_depth);
    }
}

static void test_mono_plays_on_both_channels(void)
{
    make_ape(1, 16, 3000);

    TEST_ASSERT_EQUAL_size_t(TOTAL, decode(ESP_OK));
    TEST_ASSERT_EQUAL_UINT8(2, info.channels);
}

static void test_seek_is_sample_exact(void)
{
    make_ape(2, 16, 2000);
    const uint64_t targets[] = {4000, 0, 1, 3000, TOTAL - 1, TOTAL, TOTAL + 5};
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("t.ape", &file), &codec));

    for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++) {
        const uint64_t expected = targets[i] < TOTAL ? targets[i] : TOTAL;
        uint64_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, targets[i], &got));
        TEST_ASSERT_EQUAL_UINT64(expected, got);
        esp_err_t err = ESP_FAIL;
        TEST_ASSERT_EQUAL_size_t(TOTAL - expected, read_all(codec, out, MAX_FRAMES, &err));
        TEST_ASSERT_EQUAL_INT(ESP_OK, err);
    }
    aka_codec_close(codec);
}

static void test_wrong_checksum_is_damage_at_every_level(void)
{
    for (int level = 1000; level <= 5000; level += 1000) {
        make_ape(2, 16, level);
        file.data[FIRST_FRAME] ^= 1;

        decode(ESP_FAIL);
    }
}

static void test_cut_file_decodes_up_to_the_cut(void)
{
    make_ape(2, 16, 2000);
    file.len = FIRST_FRAME + FRAME_BYTES; // one frame of three

    const size_t frames = decode(ESP_ERR_INVALID_SIZE);

    TEST_ASSERT_TRUE(frames >= BLOCKS_PER_FRAME && frames < TOTAL);
}

static void test_too_many_channels_and_old_versions_are_unsupported(void)
{
    make_ape(6, 16, 2000);
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, open_error());

    make_ape(2, 16, 2000);
    file.data[4] = 3940 & 0xff;
    file.data[5] = 3940 >> 8;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, open_error());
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
    memcpy(file.data, "MAC ", 4); // the magic, then noise
    TEST_ASSERT_NOT_EQUAL(ESP_OK, open_error());

    make_ape(2, 16, 2000);
    file.len = (DESCRIPTOR_BYTES + HEADER_BYTES) / 2;
    TEST_ASSERT_NOT_EQUAL(ESP_OK, open_error());
}

// Damage anywhere must end in an error or in audio, never in a crash or a hang.
static void test_damaged_bytes_never_crash(void)
{
    make_ape(2, 16, 4000);
    static blob_t good;
    good = file;
    srand(2);

    for (int round = 0; round < 300; round++) {
        file = good;
        for (int i = 0; i < 1 + round % 8; i++) {
            file.data[(size_t)rand() % file.len] ^= (uint8_t)(1 + rand() % 255);
        }
        aka_codec_t *codec = NULL;
        if (aka_codec_open(save("t.ape", &file), &codec) != ESP_OK) {
            continue;
        }
        for (int chunk = 0; chunk < 16; chunk++) {
            size_t got = 0;
            if (aka_codec_read(codec, out, 1024, &got) != ESP_OK || got == 0) {
                break;
            }
        }
        uint64_t at = 0;
        size_t got = 0;
        aka_codec_seek(codec, 4000, &at);
        aka_codec_read(codec, out, 1024, &got);
        aka_codec_close(codec);
    }
}

#define OLD_HEADER_BYTES 32
#define NO_WAV_HEADER 32
#define NOISE_BYTES 16384
#define NOISE_ROUNDS 100 // without the clamp on the bit count, round 2 divides by zero

// A version 3.97 file whose one frame is noise: the older entropy coder reads
// whatever it gets.
static void make_noise_ape(void)
{
    file.len = 0;
    put(&file, "MAC ", 4);
    put_le(&file, 3970, 2);
    put_le(&file, 2000, 2);
    put_le(&file, NO_WAV_HEADER, 2);
    put_le(&file, 2, 2); // channels
    put_le(&file, 44100, 4);
    put_le(&file, 0, 4); // WAV header
    put_le(&file, 0, 4); // trailing data
    put_le(&file, 1, 4); // frames
    put_le(&file, 8192, 4);
    put_le(&file, OLD_HEADER_BYTES + 4, 4); // seek table
    for (int i = 0; i < NOISE_BYTES; i++) {
        put_le(&file, (uint32_t)rand(), 1);
    }
}

static void test_noise_in_an_old_file_never_crashes(void)
{
    srand(3);

    for (int round = 0; round < NOISE_ROUNDS; round++) {
        make_noise_ape();
        aka_codec_t *codec = NULL;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("t.ape", &file), &codec));
        esp_err_t err = ESP_OK;
        read_all(codec, out, MAX_FRAMES, &err);
        TEST_ASSERT_NOT_EQUAL(ESP_OK, err);
        aka_codec_close(codec);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_known_by_extension_and_magic);
    RUN_TEST(test_every_level_and_width);
    RUN_TEST(test_mono_plays_on_both_channels);
    RUN_TEST(test_seek_is_sample_exact);
    RUN_TEST(test_wrong_checksum_is_damage_at_every_level);
    RUN_TEST(test_cut_file_decodes_up_to_the_cut);
    RUN_TEST(test_too_many_channels_and_old_versions_are_unsupported);
    RUN_TEST(test_empty_random_and_half_a_header_are_errors);
    RUN_TEST(test_damaged_bytes_never_crash);
    RUN_TEST(test_noise_in_an_old_file_never_crashes);
    return UNITY_END();
}
