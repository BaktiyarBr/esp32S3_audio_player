// The WMA decoder: level and length against the signal, seeking and broken
// input. The fixtures are one second of sines, encoded by ffmpeg's wmav2:
// tones.wma 44100 Hz, 1000 Hz at 0.5 and 1500 Hz at 0.25, 64 kbit/s;
// mono16k.wma 16000 Hz, 1000 Hz at 0.5, 24 kbit/s.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "audio_files.h"
#include "rockbox/wmadec.h"
#include "unity.h"

#define MAX_FRAMES 65536
#define CODEC_FRAME_MAX 2048
#define RMS_TOLERANCE_DB 0.5
#define TONES_FRAMES 44100
#define MONO_FRAMES 16000

static blob_t file;
static int32_t out[MAX_FRAMES * 2];
static int32_t linear[MAX_FRAMES * 2];
static aka_codec_info_t info;

void setUp(void) {}
void tearDown(void) {}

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
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("t.wma", &file), &codec));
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
    esp_err_t err = aka_codec_open(save("t.wma", &file), &codec);
    TEST_ASSERT_NULL(codec);
    return err;
}

static double rms_dbfs(const int32_t *samples, size_t frames, int channel)
{
    double sum = 0;
    for (size_t i = 0; i < frames; i++) {
        const double value = samples[2 * i + channel] / 2147483648.0;
        sum += value * value;
    }
    return 10.0 * log10(sum / (double)frames);
}

static double sine_dbfs(double amplitude)
{
    return 20.0 * log10(amplitude / sqrt(2.0));
}

static void test_known_by_extension_and_magic_with_its_level_and_length(void)
{
    load("tones.wma");

    const size_t frames = decode(ESP_OK);

    TEST_ASSERT_EQUAL_UINT32(44100, info.sample_rate);
    TEST_ASSERT_EQUAL_UINT8(16, info.bit_depth);
    TEST_ASSERT_EQUAL_UINT8(2, info.channels);
    TEST_ASSERT_INT_WITHIN(CODEC_FRAME_MAX, TONES_FRAMES, frames);
    TEST_ASSERT_TRUE(fabs(rms_dbfs(out, TONES_FRAMES, 0) - sine_dbfs(0.5)) <= RMS_TOLERANCE_DB);
    TEST_ASSERT_TRUE(fabs(rms_dbfs(out, TONES_FRAMES, 1) - sine_dbfs(0.25)) <= RMS_TOLERANCE_DB);
}

// The first sample out is the file's first one, in the source's polarity.
static void test_output_lines_up_with_the_signal(void)
{
    load("tones.wma");
    decode(ESP_OK);
    double worst = 0;

    for (size_t i = 4096; i < 8192; i++) {
        const double expected = 0.5 * sin(2.0 * 3.14159265358979 * 1000.0 * (double)i / 44100.0);
        worst = fmax(worst, fabs(out[2 * i] / 2147483648.0 - expected));
    }

    TEST_ASSERT_TRUE(worst < 0.02);
}

static void test_mono_plays_on_both_channels(void)
{
    load("mono16k.wma");

    const size_t frames = decode(ESP_OK);

    TEST_ASSERT_EQUAL_UINT8(2, info.channels);
    TEST_ASSERT_INT_WITHIN(CODEC_FRAME_MAX, MONO_FRAMES, frames);
    TEST_ASSERT_TRUE(fabs(rms_dbfs(out, MONO_FRAMES, 0) - sine_dbfs(0.5)) <= RMS_TOLERANCE_DB);
    for (size_t i = 0; i < frames; i++) {
        TEST_ASSERT_EQUAL_INT32(out[2 * i], out[2 * i + 1]);
    }
}

static void test_seek_lands_within_a_codec_frame_and_matches(void)
{
    load("tones.wma");
    const size_t total = decode(ESP_OK);
    memcpy(linear, out, total * 2 * sizeof(out[0]));
    const uint64_t targets[] = {22050, 1, 0, 40000, 8192, TONES_FRAMES};
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("t.wma", &file), &codec));

    for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++) {
        uint64_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, targets[i], &got));
        TEST_ASSERT_TRUE(got <= targets[i] && targets[i] - got <= CODEC_FRAME_MAX);
        esp_err_t err = ESP_FAIL;
        const size_t frames = read_all(codec, out, MAX_FRAMES, &err);
        TEST_ASSERT_EQUAL_INT(ESP_OK, err);
        TEST_ASSERT_EQUAL_size_t(total - got, frames);
        TEST_ASSERT_EQUAL_INT32_ARRAY(linear + 2 * got, out, 2 * frames);
    }
    aka_codec_close(codec);
}

static void test_stream_that_cannot_seek_decodes(void)
{
    load("tones.wma");
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open_src(stream_of(&file), "wma", &codec));
    esp_err_t err = ESP_FAIL;
    uint64_t got = 0;

    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, aka_codec_seek(codec, 10, &got));
    TEST_ASSERT_INT_WITHIN(CODEC_FRAME_MAX, TONES_FRAMES,
                           read_all(codec, out, MAX_FRAMES, &err));
    TEST_ASSERT_EQUAL_INT(ESP_OK, err);
    aka_codec_close(codec);
    TEST_ASSERT_EQUAL_INT(0, streams_open());
}

static void test_cut_file_decodes_up_to_the_cut(void)
{
    load("tones.wma");
    file.len = file.len * 2 / 3;

    const size_t frames = decode(ESP_ERR_INVALID_SIZE);

    TEST_ASSERT_TRUE(frames > 0 && frames < TONES_FRAMES);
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

    load("tones.wma");
    memset(file.data + 16, 0xff, 64); // the magic, then noise
    TEST_ASSERT_NOT_EQUAL(ESP_OK, open_error());

    load("tones.wma");
    file.len = 40; // inside the header object
    TEST_ASSERT_NOT_EQUAL(ESP_OK, open_error());
    file.len = 200;
    TEST_ASSERT_NOT_EQUAL(ESP_OK, open_error());
}

// Damage anywhere must end in an error or in audio, never in a crash or a hang.
static void test_damaged_bytes_never_crash(void)
{
    load("tones.wma");
    static blob_t good;
    good = file;
    srand(2);

    for (int round = 0; round < 150; round++) {
        file = good;
        for (int i = 0; i < 1 + round % 8; i++) {
            file.data[(size_t)rand() % (round % 2 ? file.len : 700)] ^= (uint8_t)(1 + rand() % 255);
        }
        aka_codec_t *codec = NULL;
        if (aka_codec_open(save("t.wma", &file), &codec) != ESP_OK) {
            continue;
        }
        for (int chunk = 0; chunk < 128; chunk++) {
            size_t got = 0;
            if (aka_codec_read(codec, out, 1024, &got) != ESP_OK || got == 0) {
                break;
            }
        }
        uint64_t at = 0;
        size_t got = 0;
        aka_codec_seek(codec, 30000, &at);
        aka_codec_read(codec, out, 1024, &got);
        aka_codec_close(codec);
    }
}

// A frame longer than a superframe: none ends in this one. After a seek its
// start is missing, so it is skipped.
static void test_superframe_without_a_frame_end_is_skipped_after_a_seek(void)
{
    static WMADecodeContext context;
    static const uint8_t superframe[64] = {0x00}; // index 0, no frames
    context.use_bit_reservoir = 1;
    context.byte_offset_bits = 8;

    TEST_ASSERT_EQUAL_INT(1, wma_decode_superframe_init(&context, superframe, sizeof(superframe)));
    TEST_ASSERT_TRUE(context.nb_frames <= 0);
}

// One frame ends here and its start is missing: the frame that begins after it
// must still be kept, or every later one would be dropped with it.
static void test_frame_that_starts_after_a_lost_one_is_kept(void)
{
    static WMADecodeContext context;
    // Index 0, one frame, and 20 bits of the lost frame (11 bit field).
    static const uint8_t superframe[64] = {0x01, 0x02, 0x80};
    const int next_frame_at = 4 + 4 + 11 + 20; // bits
    context.use_bit_reservoir = 1;
    context.byte_offset_bits = 8;

    TEST_ASSERT_EQUAL_INT(1, wma_decode_superframe_init(&context, superframe, sizeof(superframe)));
    TEST_ASSERT_EQUAL_INT(0, context.nb_frames);
    TEST_ASSERT_EQUAL_INT(next_frame_at % 8, context.last_bitoffset);
    TEST_ASSERT_EQUAL_INT((int)sizeof(superframe) - next_frame_at / 8,
                          context.last_superframe_len);
    // The first frame to start in a superframe names its own block sizes.
    TEST_ASSERT_EQUAL_INT(1, context.reset_block_lengths);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_known_by_extension_and_magic_with_its_level_and_length);
    RUN_TEST(test_output_lines_up_with_the_signal);
    RUN_TEST(test_mono_plays_on_both_channels);
    RUN_TEST(test_seek_lands_within_a_codec_frame_and_matches);
    RUN_TEST(test_superframe_without_a_frame_end_is_skipped_after_a_seek);
    RUN_TEST(test_frame_that_starts_after_a_lost_one_is_kept);
    RUN_TEST(test_stream_that_cannot_seek_decodes);
    RUN_TEST(test_cut_file_decodes_up_to_the_cut);
    RUN_TEST(test_empty_random_and_half_a_header_are_errors);
    RUN_TEST(test_damaged_bytes_never_crash);
    return UNITY_END();
}
