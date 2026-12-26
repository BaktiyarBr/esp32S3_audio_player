// The registered decoder, through aka_codec: recognition, what comes out of
// Vorbis, Opus and FLAC in Ogg and Matroska, and seeking.
#include <stdio.h>
#include <stdlib.h>

#include "vectors_signal.h"

#define VORBIS_FRAMES 13230
#define OPUS_FRAMES 14400
#define OPUS_DELAY 312 // libopus' pre-skip at 48 kHz
#define FLAC_FRAMES 13230
#define APPENDED_AT_MS 300 // where the first file ends

void setUp(void)
{
    aka_host_log_reset();
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL_UINT(0, heap_blocks);
}

static void test_valid_headers_are_recognised_by_extension_and_magic(void)
{
    static const struct {
        const uint8_t *data;
        size_t len;
        const char *hint;
    } files[] = {
        {vorbis_ogg, sizeof(vorbis_ogg), "ogg"},   {vorbis_ogg, sizeof(vorbis_ogg), "OGG"},
        {vorbis_ogg, sizeof(vorbis_ogg), NULL},    {vorbis_ogg, sizeof(vorbis_ogg), "audio/ogg"},
        {opus_ogg, sizeof(opus_ogg), "opus"},      {opus_ogg, sizeof(opus_ogg), "audio/opus"},
        {flac_mka, sizeof(flac_mka), "mka"},       {flac_mka, sizeof(flac_mka), NULL},
    };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        aka_codec_t *codec = opened(files[i].data, files[i].len, files[i].hint);
        TEST_ASSERT_EQUAL_UINT(2, aka_codec_info(codec)->channels);
        TEST_ASSERT_EQUAL_UINT(16, aka_codec_info(codec)->bit_depth);
        aka_codec_close(codec);
    }
    TEST_ASSERT_FALSE(logged("ext mismatch"));
    // The magic decides over a wrong name.
    aka_codec_close(opened(flac_mka, sizeof(flac_mka), "flac"));
}

static void test_an_empty_stream_is_an_error(void)
{
    size_t frames = 0;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, decode(vorbis_ogg, 0, "ogg", &frames, NULL));
    TEST_ASSERT_TRUE(logged("codec: error empty"));
}

static void test_random_bytes_are_an_error(void)
{
    static uint8_t noise[4096];
    srand(1);
    for (size_t i = 0; i < sizeof(noise); i++) {
        noise[i] = (uint8_t)rand();
    }
    size_t frames = 0;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED,
                          decode(noise, sizeof(noise), "ogg", &frames, NULL));
    // Behind either magic, too.
    memcpy(noise, "OggS", 4);
    TEST_ASSERT_NOT_EQUAL(ESP_OK, decode(noise, sizeof(noise), "ogg", &frames, NULL));
    memcpy(noise, "\x1a\x45\xdf\xa3", 4);
    TEST_ASSERT_NOT_EQUAL(ESP_OK, decode(noise, sizeof(noise), "mka", &frames, NULL));
    TEST_ASSERT_EQUAL_UINT(0, frames);
}

// The headers of each file, cut in the middle, and the file cut within its magic.
static void test_a_header_cut_in_half_is_an_error(void)
{
    static const struct {
        const uint8_t *data;
        size_t len;
    } cuts[] = {{vorbis_ogg, 2000}, {vorbis_ogg, 40}, {vorbis_ogg, 2},  {opus_ogg, 60},
                {flac_mka, 200},    {flac_mka, 20},   {vorbis_mka, 500}};
    for (size_t i = 0; i < sizeof(cuts) / sizeof(cuts[0]); i++) {
        size_t frames = 0;
        TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE,
                              decode(cuts[i].data, cuts[i].len, NULL, &frames, NULL));
        TEST_ASSERT_EQUAL_UINT(0, frames);
    }
}

static void test_vorbis_decodes_to_the_source(void)
{
    size_t frames = 0;
    aka_codec_info_t info;
    TEST_ASSERT_EQUAL_INT(ESP_OK,
                          decode(vorbis_ogg, sizeof(vorbis_ogg), "ogg", &frames, &info));
    TEST_ASSERT_EQUAL_UINT(44100, info.sample_rate);
    TEST_ASSERT_EQUAL_UINT(0, info.encoder_delay);
    TEST_ASSERT_EQUAL_UINT64(VORBIS_FRAMES, info.total_frames);
    TEST_ASSERT_EQUAL_UINT(VORBIS_FRAMES, frames); // the last page trims the end
    TEST_ASSERT_TRUE(snr_db(out, 0, frames, left_at, 0) > 20);
    TEST_ASSERT_TRUE(snr_db(out, 1, frames, right_at, 0) > 20);
}

static void test_opus_decodes_to_the_source_behind_its_delay(void)
{
    size_t frames = 0;
    aka_codec_info_t info;
    TEST_ASSERT_EQUAL_INT(ESP_OK, decode(opus_ogg, sizeof(opus_ogg), "opus", &frames, &info));
    TEST_ASSERT_EQUAL_UINT(48000, info.sample_rate);
    TEST_ASSERT_EQUAL_UINT(OPUS_DELAY, info.encoder_delay);
    TEST_ASSERT_EQUAL_UINT(OPUS_FRAMES + OPUS_DELAY, info.total_frames);
    TEST_ASSERT_EQUAL_UINT(OPUS_FRAMES + OPUS_DELAY, frames);
    TEST_ASSERT_TRUE(snr_db(out, 0, frames, left_at, OPUS_DELAY) > 15);
    TEST_ASSERT_TRUE(snr_db(out, 1, frames, right_at, OPUS_DELAY) > 15);
}

static void test_flac_in_matroska_is_bit_exact(void)
{
    const struct {
        const uint8_t *data;
        size_t len;
    } files[] = {{flac_mka, sizeof(flac_mka)}, {flac_live_mka, sizeof(flac_live_mka)}};
    for (size_t f = 0; f < 2; f++) { // and as written live, the segment without a size
        size_t frames = 0;
        aka_codec_info_t info;
        TEST_ASSERT_EQUAL_INT(ESP_OK,
                              decode(files[f].data, files[f].len, "mka", &frames, &info));
        TEST_ASSERT_EQUAL_UINT(FLAC_FRAMES, frames);
        for (size_t i = 0; i < frames; i++) {
            TEST_ASSERT_EQUAL_INT32(left_at((int)i), out[2 * i]);
            TEST_ASSERT_EQUAL_INT32(right_at((int)i), out[2 * i + 1]);
        }
    }
}

// Remuxed without re-encoding, so that it decodes to the same samples.
static void same_as_in_ogg(const uint8_t *ogg, size_t ogg_len, const uint8_t *mka,
                           size_t mka_len)
{
    size_t frames = 0;
    size_t in_mka = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, decode(ogg, ogg_len, "ogg", &frames, NULL));
    memcpy(again, out, frames * 2 * sizeof(*out));
    TEST_ASSERT_EQUAL_INT(ESP_OK, decode(mka, mka_len, "mka", &in_mka, NULL));
    TEST_ASSERT_TRUE(in_mka >= frames); // Ogg trims what Matroska keeps
    TEST_ASSERT_TRUE(in_mka < frames + 2048);
    TEST_ASSERT_EQUAL_INT32_ARRAY(again, out, frames * 2);
}

static void test_vorbis_and_opus_in_matroska_decode_as_in_ogg(void)
{
    same_as_in_ogg(vorbis_ogg, sizeof(vorbis_ogg), vorbis_mka, sizeof(vorbis_mka));
    same_as_in_ogg(opus_ogg, sizeof(opus_ogg), opus_mka, sizeof(opus_mka));
}

static void test_mono_comes_out_on_both_channels(void)
{
    const struct {
        const uint8_t *data;
        size_t len;
    } files[] = {{vorbis_mono_ogg, sizeof(vorbis_mono_ogg)},
                 {opus_mono_ogg, sizeof(opus_mono_ogg)}};
    for (size_t f = 0; f < 2; f++) {
        size_t frames = 0;
        TEST_ASSERT_EQUAL_INT(ESP_OK,
                              decode(files[f].data, files[f].len, "ogg", &frames, NULL));
        TEST_ASSERT_TRUE(frames >= 4410);
        for (size_t i = 0; i < frames; i++) {
            TEST_ASSERT_EQUAL_INT32(out[2 * i], out[2 * i + 1]);
        }
    }
    TEST_ASSERT_FALSE(logged("downmix"));
}

// The sources are 5.1 with the two test signals in front left and right, and
// Vorbis' order is left, centre, right: the first two are left and centre.
static void test_more_than_two_channels_play_the_first_two(void)
{
    size_t frames = 0;
    TEST_ASSERT_EQUAL_INT(
        ESP_OK, decode(vorbis_six_ogg, sizeof(vorbis_six_ogg), "ogg", &frames, NULL));
    TEST_ASSERT_TRUE(logged("codec: warn downmix"));
    TEST_ASSERT_TRUE(snr_db(out, 0, frames, left_at, 0) > 15);
    for (size_t i = 0; i < frames; i++) {
        TEST_ASSERT_INT32_WITHIN(1 << 22, 0, out[2 * i + 1]); // the silent centre
    }
    aka_host_log_reset();
    TEST_ASSERT_EQUAL_INT(ESP_OK,
                          decode(opus_six_ogg, sizeof(opus_six_ogg), "opus", &frames, NULL));
    TEST_ASSERT_TRUE(logged("codec: warn downmix"));
    TEST_ASSERT_TRUE(frames >= 4800);
}

// Seeks to many frames and compares what follows with a decode from the start;
// `tolerance` is how far the two may differ.
static void check_seeks(const uint8_t *data, size_t len, int32_t tolerance)
{
    esp_err_t err = ESP_OK;
    aka_codec_t *codec = opened(data, len, NULL);
    const size_t frames = drain(codec, out, 4096, &err);
    TEST_ASSERT_EQUAL_INT(ESP_OK, err);
    const size_t targets[] = {frames / 2, 0, 1, 1023, 1024, 4999, frames - 1,
                              frames - 700, frames, frames / 3, 37};
    for (size_t t = 0; t < sizeof(targets) / sizeof(targets[0]); t++) {
        uint64_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, targets[t], &got));
        TEST_ASSERT_EQUAL_UINT64(targets[t], got);
        const size_t left = drain(codec, again, 700, &err);
        TEST_ASSERT_EQUAL_INT(ESP_OK, err);
        TEST_ASSERT_EQUAL_UINT(frames - targets[t], left);
        for (size_t i = 0; i < left * 2; i++) {
            char where[80];
            snprintf(where, sizeof(where), "len=%zu target=%zu sample=%zu", len, targets[t], i);
            TEST_ASSERT_INT32_WITHIN_MESSAGE(tolerance, out[2 * targets[t] + i], again[i], where);
        }
    }
    aka_codec_close(codec);
}

static void test_seeks_land_on_the_frame_asked_for(void)
{
    check_seeks(vorbis_ogg, sizeof(vorbis_ogg), 0);
    check_seeks(flac_mka, sizeof(flac_mka), 0);
    check_seeks(flac_live_mka, sizeof(flac_live_mka), 0);
    check_seeks(vorbis_mka, sizeof(vorbis_mka), 0);
    // Opus' state after its pre-roll is close, not identical.
    check_seeks(opus_ogg, sizeof(opus_ogg), 1 << 21);
    check_seeks(opus_mka, sizeof(opus_mka), 1 << 21);
}

static void test_a_seek_beyond_the_end_stops_there(void)
{
    aka_codec_t *codec = opened(vorbis_ogg, sizeof(vorbis_ogg), "ogg");
    uint64_t got = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, UINT64_MAX - 1, &got));
    TEST_ASSERT_EQUAL_UINT64(VORBIS_FRAMES, got);
    esp_err_t err = ESP_OK;
    TEST_ASSERT_EQUAL_UINT(0, drain(codec, out, 100, &err));
    TEST_ASSERT_EQUAL_INT(ESP_OK, err);
    aka_codec_close(codec);
}

static void test_a_source_that_cannot_seek_plays_and_does_not_seek(void)
{
    const struct {
        const uint8_t *data;
        size_t len;
        size_t at_least;
    } files[] = {{vorbis_ogg, sizeof(vorbis_ogg), VORBIS_FRAMES},
                 {opus_ogg, sizeof(opus_ogg), OPUS_FRAMES + OPUS_DELAY},
                 {flac_mka, sizeof(flac_mka), FLAC_FRAMES},
                 {flac_live_mka, sizeof(flac_live_mka), FLAC_FRAMES},
                 {vorbis_mka, sizeof(vorbis_mka), VORBIS_FRAMES}};
    for (size_t f = 0; f < sizeof(files) / sizeof(files[0]); f++) {
        aka_codec_t *codec = NULL;
        TEST_ASSERT_EQUAL_INT(
            ESP_OK, aka_codec_open_src(memory(files[f].data, files[f].len, false), NULL, &codec));
        uint64_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, aka_codec_seek(codec, 100, &got));
        esp_err_t err = ESP_OK;
        const size_t frames = drain(codec, out, 1000, &err);
        TEST_ASSERT_EQUAL_INT(ESP_OK, err);
        TEST_ASSERT_TRUE(frames >= files[f].at_least);
        aka_codec_close(codec);
    }
}

static void test_decoding_does_not_allocate(void)
{
    const struct {
        const uint8_t *data;
        size_t len;
    } files[] = {{vorbis_ogg, sizeof(vorbis_ogg)},
                 {vorbis_six_ogg, sizeof(vorbis_six_ogg)},
                 {vorbis_hires_ogg, sizeof(vorbis_hires_ogg)},
                 {opus_ogg, sizeof(opus_ogg)},
                 {flac_mka, sizeof(flac_mka)}};
    for (size_t f = 0; f < sizeof(files) / sizeof(files[0]); f++) {
        aka_codec_t *codec = opened(files[f].data, files[f].len, NULL);
        const unsigned calls = heap_calls;
        esp_err_t err = ESP_OK;
        drain(codec, out, 4096, &err);
        uint64_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, 2000, &got));
        drain(codec, out, 4096, &err);
        TEST_ASSERT_EQUAL_UINT(calls, heap_calls);
        aka_codec_close(codec);
    }
}

// The live file with its clusters appended to it again, the timestamps going
// on and the frame numbers starting over, as appending files does.
static size_t appended(uint8_t *into)
{
    static const uint8_t cluster_id[] = {0x1f, 0x43, 0xb6, 0x75};
    memcpy(into, flac_live_mka, sizeof(flac_live_mka));
    size_t len = sizeof(flac_live_mka);
    size_t at = 0;
    while (memcmp(flac_live_mka + at, cluster_id, sizeof(cluster_id)) != 0) {
        at++;
    }
    while (at + 15 < sizeof(flac_live_mka)) {
        size_t next = at + 4;
        while (next + 4 <= sizeof(flac_live_mka)
               && memcmp(flac_live_mka + next, cluster_id, sizeof(cluster_id)) != 0) {
            next++;
        }
        next = next + 4 <= sizeof(flac_live_mka) ? next : sizeof(flac_live_mka);
        // Id, a size of two bytes, a CRC-32 element, then the Timestamp element.
        TEST_ASSERT_EQUAL_HEX8(0x40, flac_live_mka[at + 4] & 0xc0);
        TEST_ASSERT_EQUAL_HEX8(0xe7, flac_live_mka[at + 12]);
        const unsigned bytes = flac_live_mka[at + 13] & 0x7f;
        unsigned time = 0;
        for (unsigned i = 0; i < bytes; i++) {
            time = time << 8 | flac_live_mka[at + 14 + i];
        }
        time += APPENDED_AT_MS;
        // The cluster grows by the byte that the longer timestamp takes.
        const unsigned size =
            ((flac_live_mka[at + 4] & 0x3f) << 8 | flac_live_mka[at + 5]) + 2 - bytes;
        memcpy(into + len, flac_live_mka + at, 12);
        into[len + 4] = (uint8_t)(0x40 | size >> 8);
        into[len + 5] = (uint8_t)size;
        len += 12;
        into[len++] = 0xe7;
        into[len++] = 0x82;
        into[len++] = (uint8_t)(time >> 8);
        into[len++] = (uint8_t)time;
        const size_t rest = at + 14 + bytes;
        memcpy(into + len, flac_live_mka + rest, next - rest);
        len += next - rest;
        at = next;
    }
    return len;
}

static void test_seeks_in_appended_flac_land_where_they_say(void)
{
    static uint8_t file[2 * sizeof(flac_live_mka) + 256];
    const size_t len = appended(file);
    aka_codec_t *codec = opened(file, len, "mka");
    esp_err_t err = ESP_OK;
    const size_t whole = drain(codec, out, 4096, &err);
    TEST_ASSERT_EQUAL_INT(ESP_OK, err);
    TEST_ASSERT_EQUAL_UINT(2 * FLAC_FRAMES, whole);
    const size_t targets[] = {0, 20000, 100, FLAC_FRAMES + 1, 26000, FLAC_FRAMES - 1, 5000};
    for (size_t t = 0; t < sizeof(targets) / sizeof(targets[0]); t++) {
        uint64_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, targets[t], &got));
        TEST_ASSERT_EQUAL_UINT64(targets[t], got);
        const size_t left = drain(codec, again, 700, &err);
        TEST_ASSERT_EQUAL_INT(ESP_OK, err);
        TEST_ASSERT_EQUAL_UINT(2 * FLAC_FRAMES - targets[t], left);
        TEST_ASSERT_EQUAL_INT32_ARRAY(out + 2 * targets[t], again, left * 2);
    }
    aka_codec_close(codec);
}

// The declared length is that of the first part only.
static void test_a_first_seek_into_the_appended_part_lands_there(void)
{
    static uint8_t file[2 * sizeof(flac_live_mka) + 256];
    const size_t len = appended(file);
    esp_err_t err = ESP_OK;
    aka_codec_t *codec = opened(file, len, "mka");
    TEST_ASSERT_EQUAL_UINT(2 * FLAC_FRAMES, drain(codec, out, 4096, &err));
    aka_codec_close(codec);
    const uint64_t targets[] = {20000, FLAC_FRAMES + 1, 2 * FLAC_FRAMES, UINT32_MAX};
    for (size_t t = 0; t < sizeof(targets) / sizeof(targets[0]); t++) {
        codec = opened(file, len, "mka");
        const uint64_t expected = targets[t] < 2 * FLAC_FRAMES ? targets[t] : 2 * FLAC_FRAMES;
        uint64_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, targets[t], &got));
        TEST_ASSERT_EQUAL_UINT64(expected, got);
        const size_t left = drain(codec, again, 700, &err);
        TEST_ASSERT_EQUAL_INT(ESP_OK, err);
        TEST_ASSERT_EQUAL_UINT(2 * FLAC_FRAMES - expected, left);
        if (left > 0) {
            TEST_ASSERT_EQUAL_INT32_ARRAY(out + 2 * expected, again, left * 2);
        }
        aka_codec_close(codec);
    }
    // Without a second part, the end is where the file says.
    codec = opened(flac_mka, sizeof(flac_mka), "mka");
    uint64_t got = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, UINT32_MAX, &got));
    TEST_ASSERT_EQUAL_UINT64(FLAC_FRAMES, got);
    TEST_ASSERT_EQUAL_UINT(0, drain(codec, again, 700, &err));
    TEST_ASSERT_EQUAL_INT(ESP_OK, err);
    aka_codec_close(codec);
}

// Every allocation of an open fails in turn: an error, and nothing left behind.
static void test_running_out_of_memory_is_an_error(void)
{
    const struct {
        const uint8_t *data;
        size_t len;
    } files[] = {{vorbis_ogg, sizeof(vorbis_ogg)},
                 {opus_ogg, sizeof(opus_ogg)},
                 {flac_mka, sizeof(flac_mka)}};
    for (size_t f = 0; f < sizeof(files) / sizeof(files[0]); f++) {
        for (unsigned nth = 1;; nth++) {
            heap_calls = 0;
            heap_fail_at = nth;
            aka_codec_t *codec = NULL;
            const esp_err_t err = aka_codec_open_src(
                memory(files[f].data, files[f].len, true), NULL, &codec);
            heap_fail_at = 0;
            if (err == ESP_OK) {
                aka_codec_close(codec);
                if (heap_calls < nth) {
                    break; // every one has been tried
                }
                continue;
            }
            TEST_ASSERT_EQUAL_INT(ESP_ERR_NO_MEM, err);
            TEST_ASSERT_EQUAL_UINT(0, heap_blocks);
        }
    }
    heap_free_bytes = 1000;
    size_t frames = 0;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NO_MEM,
                          decode(vorbis_ogg, sizeof(vorbis_ogg), "ogg", &frames, NULL));
    heap_free_bytes = 8 * 1024 * 1024;
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_valid_headers_are_recognised_by_extension_and_magic);
    RUN_TEST(test_an_empty_stream_is_an_error);
    RUN_TEST(test_random_bytes_are_an_error);
    RUN_TEST(test_a_header_cut_in_half_is_an_error);
    RUN_TEST(test_vorbis_decodes_to_the_source);
    RUN_TEST(test_opus_decodes_to_the_source_behind_its_delay);
    RUN_TEST(test_flac_in_matroska_is_bit_exact);
    RUN_TEST(test_vorbis_and_opus_in_matroska_decode_as_in_ogg);
    RUN_TEST(test_mono_comes_out_on_both_channels);
    RUN_TEST(test_more_than_two_channels_play_the_first_two);
    RUN_TEST(test_seeks_land_on_the_frame_asked_for);
    RUN_TEST(test_a_seek_beyond_the_end_stops_there);
    RUN_TEST(test_seeks_in_appended_flac_land_where_they_say);
    RUN_TEST(test_a_first_seek_into_the_appended_part_lands_there);
    RUN_TEST(test_a_source_that_cannot_seek_plays_and_does_not_seek);
    RUN_TEST(test_decoding_does_not_allocate);
    RUN_TEST(test_running_out_of_memory_is_an_error);
    return UNITY_END();
}
