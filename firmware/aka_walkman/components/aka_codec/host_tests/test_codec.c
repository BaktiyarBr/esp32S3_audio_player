// The registry and the choice of a decoder.
#include <string.h>

#include "audio_files.h"
#include "host_log.h"
#include "unity.h"

#define FRAMES 100

static blob_t wav;
static int fake_opens;
static int fake_closes;

static bool fake_probe(const uint8_t *head, size_t len)
{
    return len >= 4 && memcmp(head, "FAKE", 4) == 0;
}

static esp_err_t fake_open(aka_src_t *src, void **state)
{
    // The decoder starts at the first byte, whatever the probe has read.
    char magic[4];
    size_t got = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_src_read_full(src, magic, sizeof(magic), &got));
    TEST_ASSERT_EQUAL_MEMORY("FAKE", magic, sizeof(magic));
    fake_opens++;
    *state = &fake_opens;
    return ESP_OK;
}

static esp_err_t fake_info(void *state, aka_codec_info_t *info)
{
    (void)state;
    *info = (aka_codec_info_t){.sample_rate = 1000, .bit_depth = 16, .channels = 1};
    return ESP_OK;
}

static esp_err_t fake_read(void *state, int32_t *frames, size_t max_frames, size_t *got)
{
    (void)state;
    (void)frames;
    (void)max_frames;
    *got = 0;
    return ESP_OK;
}

static esp_err_t fake_seek(void *state, uint64_t frame, uint64_t *got)
{
    (void)state;
    *got = frame;
    return ESP_OK;
}

static void fake_close(void *state)
{
    (void)state;
    fake_closes++;
}

static const struct aka_decoder_ops fake_ops = {.open = fake_open,
                                                .info = fake_info,
                                                .read = fake_read,
                                                .seek = fake_seek,
                                                .close = fake_close};

AKA_DECODER(fake, "fake fk", "audio/fake", fake_probe, &fake_ops);

void setUp(void)
{
    static uint8_t samples[FRAMES * 4];
    for (size_t i = 0; i < sizeof(samples); i++) {
        samples[i] = (uint8_t)(i * 7);
    }
    make_wav(&wav, 2, 44100, 16, samples, sizeof(samples));
    aka_host_log_reset();
    fake_opens = 0;
    fake_closes = 0;
}

void tearDown(void) {}

static const char *fake_file(const char *name)
{
    static blob_t fake;
    fake.len = 0;
    put(&fake, "FAKE data", 9);
    return save(name, &fake);
}

static bool logged_mismatch(void)
{
    return strstr(aka_host_log_text(), "codec: ext mismatch") != NULL;
}

static void test_a_registered_decoder_opens_its_extension(void)
{
    aka_codec_t *codec = NULL;

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(fake_file("x.fake"), &codec));
    TEST_ASSERT_EQUAL_UINT32(1000, aka_codec_info(codec)->sample_rate);
    aka_codec_close(codec);

    TEST_ASSERT_EQUAL_INT(1, fake_opens);
    TEST_ASSERT_EQUAL_INT(1, fake_closes);
    TEST_ASSERT_FALSE(logged_mismatch());
}

static void test_a_renamed_wav_opens_with_a_mismatch_log(void)
{
    aka_codec_t *codec = NULL;

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("renamed.bin", &wav), &codec));
    TEST_ASSERT_EQUAL_UINT32(44100, aka_codec_info(codec)->sample_rate);
    TEST_ASSERT_TRUE(logged_mismatch());
    aka_codec_close(codec);
}

static void test_the_probe_beats_a_wrong_hint_of_another_decoder(void)
{
    aka_codec_t *codec = NULL;

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("wave.fake", &wav), &codec));
    TEST_ASSERT_EQUAL_INT(0, fake_opens);
    TEST_ASSERT_TRUE(logged_mismatch());
    aka_codec_close(codec);
}

static void test_extensions_and_mime_types_are_hints_in_any_case(void)
{
    const char *hints[] = {"wav", ".WAV", "wave", "Audio/X-Wav", "audio/wav; rate=1", NULL};

    for (size_t i = 0; i < sizeof(hints) / sizeof(hints[0]); i++) {
        aka_codec_t *codec = NULL;
        aka_host_log_reset();
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open_src(stream_of(&wav), hints[i], &codec));
        TEST_ASSERT_FALSE(logged_mismatch());
        aka_codec_close(codec);
    }
}

static void test_unknown_magic_is_unsupported(void)
{
    static blob_t noise;
    noise.len = 0;
    put(&noise, "neither one thing nor another", 29);
    aka_codec_t *codec = NULL;

    esp_err_t err = aka_codec_open(save("noise.xyz", &noise), &codec);

    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, err);
    TEST_ASSERT_NULL(codec);
    TEST_ASSERT_EQUAL_STRING("unsupported", aka_codec_err_name(err));
}

static void test_a_stream_is_closed_when_nothing_opens_it(void)
{
    static blob_t noise;
    noise.len = 0;
    put(&noise, "nothing", 7);
    aka_codec_t *codec = NULL;

    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED,
                          aka_codec_open_src(stream_of(&noise), "wav", &codec));
    TEST_ASSERT_EQUAL_INT(0, streams_open());
}

static void test_a_source_that_cannot_seek_gives_the_same_samples(void)
{
    static int32_t from_file[FRAMES * 2];
    static int32_t from_stream[FRAMES * 2];
    aka_codec_t *codec = NULL;
    esp_err_t err = ESP_FAIL;

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open(save("same.wav", &wav), &codec));
    TEST_ASSERT_EQUAL_size_t(FRAMES, read_all(codec, from_file, FRAMES, &err));
    aka_codec_close(codec);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open_src(stream_of(&wav), "audio/wav", &codec));
    TEST_ASSERT_EQUAL_size_t(FRAMES, read_all(codec, from_stream, FRAMES, &err));
    aka_codec_close(codec);

    TEST_ASSERT_EQUAL_INT(ESP_OK, err);
    TEST_ASSERT_EQUAL_INT32_ARRAY(from_file, from_stream, FRAMES * 2);
    TEST_ASSERT_EQUAL_INT(0, streams_open());
}

static void test_an_empty_file_is_truncated(void)
{
    static blob_t empty;
    aka_codec_t *codec = NULL;

    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, aka_codec_open(save("empty.mp3", &empty), &codec));
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "codec: error empty"));
}

static void test_a_missing_file_is_not_found(void)
{
    aka_codec_t *codec = NULL;

    esp_err_t err = aka_codec_open("./no_such_file.wav", &codec);

    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, err);
    TEST_ASSERT_EQUAL_STRING("not found", aka_codec_err_name(err));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_registered_decoder_opens_its_extension);
    RUN_TEST(test_a_renamed_wav_opens_with_a_mismatch_log);
    RUN_TEST(test_the_probe_beats_a_wrong_hint_of_another_decoder);
    RUN_TEST(test_extensions_and_mime_types_are_hints_in_any_case);
    RUN_TEST(test_unknown_magic_is_unsupported);
    RUN_TEST(test_a_stream_is_closed_when_nothing_opens_it);
    RUN_TEST(test_a_source_that_cannot_seek_gives_the_same_samples);
    RUN_TEST(test_an_empty_file_is_truncated);
    RUN_TEST(test_a_missing_file_is_not_found);
    return UNITY_END();
}
