// Streams that are cut, damaged or put together unusually: an error at the right
// place, never a silent gap.
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "aka_decode_run.h"
#include "ogg_writer.h"
#include "vectors_signal.h"
#include "vorbis_headers.h"

#define VORBIS_FRAMES 13230
#define PACKET_FRAMES 960 // of an Opus packet of 20 ms
#define TOC_20_MS 0xfc    // CELT, full band, stereo; alone it is a silent packet
#define PAGES_MAX 64
#define BUILT_BYTES (1024 * 1024)

static uint8_t built[BUILT_BYTES];
static uint8_t copy[64 * 1024];

void setUp(void)
{
    aka_host_log_reset();
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL_UINT(0, heap_blocks);
}

// Where the pages of a stream start; returns how many.
static size_t pages_of(const uint8_t *data, size_t len, size_t *offsets)
{
    size_t count = 0;
    size_t at = 0;
    while (at + 27 <= len && count < PAGES_MAX) {
        offsets[count++] = at;
        const unsigned segments = data[at + 26];
        size_t size = 27 + segments;
        for (unsigned i = 0; i < segments; i++) {
            size += data[at + 27 + i];
        }
        at += size;
    }
    return count;
}

static int64_t granule_of(const uint8_t *page)
{
    int64_t granule = 0;
    for (int i = 7; i >= 0; i--) {
        granule = granule << 8 | page[6 + i];
    }
    return granule;
}

// Decodes a file as the `decode` command does.
static esp_err_t run(const uint8_t *data, size_t len, uint64_t seek, const char *name)
{
    static int32_t buffer[AKA_DECODE_BUFFER_FRAMES * 2];
    FILE *file = fopen(name, "wb");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_UINT(len, fwrite(data, 1, len, file));
    fclose(file);
    aka_decode_result_t result;
    const esp_err_t err = aka_decode_run(name, seek, buffer, NULL, &result);
    unlink(name);
    return err;
}

static void test_a_truncated_stream_decodes_up_to_the_cut(void)
{
    const struct {
        const uint8_t *data;
        size_t len;
        const char *name;
    } files[] = {{vorbis_ogg, sizeof(vorbis_ogg), "cut.ogg"},
                 {opus_ogg, sizeof(opus_ogg), "cut.opus"},
                 {flac_mka, sizeof(flac_mka), "cut_flac.mka"},
                 {vorbis_mka, sizeof(vorbis_mka), "cut_vorbis.mka"}};
    for (size_t f = 0; f < sizeof(files) / sizeof(files[0]); f++) {
        const size_t len = files[f].len * 3 / 4;
        size_t frames = 0;
        TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE,
                              decode(files[f].data, len, NULL, &frames, NULL));
        TEST_ASSERT_TRUE(frames > 1000);
        aka_host_log_reset();
        TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE,
                              run(files[f].data, len, AKA_DECODE_NO_SEEK, files[f].name));
        TEST_ASSERT_TRUE(logged("codec: truncated frames="));
    }
}

// Cut anywhere: an error or the whole thing, and never a hang.
static void test_every_cut_ends(void)
{
    const struct {
        const uint8_t *data;
        size_t len;
    } files[] = {{vorbis_ogg, sizeof(vorbis_ogg)}, {opus_ogg, sizeof(opus_ogg)},
                 {flac_mka, sizeof(flac_mka)},     {flac_live_mka, sizeof(flac_live_mka)},
                 {vorbis_mka, sizeof(vorbis_mka)}, {opus_mka, sizeof(opus_mka)}};
    alarm(20);
    for (size_t f = 0; f < sizeof(files) / sizeof(files[0]); f++) {
        for (size_t len = 0; len < files[f].len; len += 1 + len / 64) {
            size_t frames = 0;
            decode(files[f].data, len, NULL, &frames, NULL);
            TEST_ASSERT_EQUAL_UINT(0, heap_blocks);
        }
    }
    alarm(0);
}

static void test_a_damaged_page_is_an_error_not_a_gap(void)
{
    size_t offsets[PAGES_MAX];
    const size_t pages = pages_of(vorbis_ogg, sizeof(vorbis_ogg), offsets);
    TEST_ASSERT_TRUE(pages >= 5);
    const size_t damaged = pages - 2;
    memcpy(copy, vorbis_ogg, sizeof(vorbis_ogg));
    copy[offsets[damaged + 1] - 1] ^= 0x10; // in the body: the checksum is off
    size_t frames = 0;
    TEST_ASSERT_EQUAL_INT(ESP_FAIL,
                          decode(copy, sizeof(vorbis_ogg), "ogg", &frames, NULL));
    TEST_ASSERT_TRUE(frames > 0 && frames < VORBIS_FRAMES);
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, run(copy, sizeof(vorbis_ogg), AKA_DECODE_NO_SEEK, "d.ogg"));
    TEST_ASSERT_TRUE(logged("codec: error "));

    // The same page left out altogether.
    memcpy(copy, vorbis_ogg, offsets[damaged]);
    const size_t rest = sizeof(vorbis_ogg) - offsets[damaged + 1];
    memcpy(copy + offsets[damaged], vorbis_ogg + offsets[damaged + 1], rest);
    TEST_ASSERT_EQUAL_INT(ESP_FAIL,
                          decode(copy, offsets[damaged] + rest, "ogg", &frames, NULL));
}

// A seek may not report a frame that it reached by stepping over damage.
static void test_seeking_into_damaged_data_is_an_error(void)
{
    size_t offsets[PAGES_MAX];
    const size_t pages = pages_of(vorbis_ogg, sizeof(vorbis_ogg), offsets);
    const size_t damaged = pages / 2 + 1;
    memcpy(copy, vorbis_ogg, sizeof(vorbis_ogg));
    copy[offsets[damaged + 1] - 1] ^= 0x10;
    // Frames that the damaged page ends.
    const int64_t from = granule_of(vorbis_ogg + offsets[damaged - 1]);
    const int64_t to = granule_of(vorbis_ogg + offsets[damaged]);
    TEST_ASSERT_TRUE(from > 0 && to > from);

    size_t frames = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, decode(vorbis_ogg, sizeof(vorbis_ogg), "ogg", &frames, NULL));
    memcpy(again, out, frames * 2 * sizeof(*out));

    aka_codec_t *codec = opened(copy, sizeof(vorbis_ogg), "ogg");
    uint64_t got = 0;
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, aka_codec_seek(codec, (uint64_t)(from + to) / 2, &got));
    size_t count = 0;
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, aka_codec_read(codec, out, 100, &count));
    TEST_ASSERT_EQUAL_UINT(0, count);
    // Before the damage all is well, until the reading gets there.
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, 100, &got));
    TEST_ASSERT_EQUAL_UINT64(100, got);
    esp_err_t err = ESP_OK;
    const size_t left = drain(codec, out, 1000, &err);
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, err);
    TEST_ASSERT_TRUE(left < VORBIS_FRAMES - 100);
    TEST_ASSERT_EQUAL_INT32_ARRAY(again + 200, out, left * 2);
    // Behind it, what a seek reports is what comes out.
    const uint64_t target = VORBIS_FRAMES - 200;
    if (aka_codec_seek(codec, target, &got) == ESP_OK) {
        TEST_ASSERT_EQUAL_UINT64(target, got);
        TEST_ASSERT_EQUAL_UINT(200, drain(codec, out, 1000, &err));
        TEST_ASSERT_EQUAL_INT32_ARRAY(again + 2 * target, out, 400);
    }
    aka_codec_close(codec);
}

static void test_seeking_past_a_cut_is_truncated(void)
{
    aka_codec_t *codec = opened(vorbis_ogg, sizeof(vorbis_ogg) * 3 / 4, "ogg");
    uint64_t got = 0;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, aka_codec_seek(codec, VORBIS_FRAMES - 10, &got));
    aka_codec_close(codec);
    codec = opened(flac_mka, sizeof(flac_mka) / 2, "mka");
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, aka_codec_seek(codec, 13000, &got));
    aka_codec_close(codec);
}

// The blocks of the FLAC vector: track 1, time, flags 0x80, then the frame.
static size_t flac_block(const uint8_t *data, size_t len, unsigned nth)
{
    for (size_t at = 0; at + 6 < len; at++) {
        if (data[at] == 0x81 && data[at + 3] == 0x80 && data[at + 4] == 0xff
            && data[at + 5] == 0xf8 && nth-- == 0) {
            return at;
        }
    }
    TEST_FAIL_MESSAGE("no such block");
    return 0;
}

static void test_damaged_or_missing_flac_frames_are_errors(void)
{
    const size_t block = flac_block(flac_mka, sizeof(flac_mka), 5);
    for (int missing = 0; missing < 2; missing++) {
        memcpy(copy, flac_mka, sizeof(flac_mka));
        if (missing) {
            copy[block] = 0x82; // now of a track that is not played
        } else {
            copy[block + 20] ^= 0x04; // the frame's checksum is off
        }
        size_t frames = 0;
        TEST_ASSERT_EQUAL_INT(ESP_FAIL, decode(copy, sizeof(flac_mka), "mka", &frames, NULL));
        TEST_ASSERT_EQUAL_UINT(5 * 1024, frames);
        aka_codec_t *codec = opened(copy, sizeof(flac_mka), "mka");
        uint64_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_FAIL, aka_codec_seek(codec, 6 * 1024 + 10, &got));
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, 2000, &got));
        TEST_ASSERT_EQUAL_UINT64(2000, got);
        aka_codec_close(codec);
    }
}

static void test_only_the_first_of_chained_streams_plays(void)
{
    memcpy(built, vorbis_ogg, sizeof(vorbis_ogg));
    memcpy(built + sizeof(vorbis_ogg), opus_ogg, sizeof(opus_ogg));
    size_t frames = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, decode(built, sizeof(vorbis_ogg) + sizeof(opus_ogg), "ogg",
                                         &frames, NULL));
    TEST_ASSERT_EQUAL_UINT(VORBIS_FRAMES, frames);
    TEST_ASSERT_TRUE(logged("codec: warn chained"));
}

static void opus_head(ogg_writer_t *ogg, unsigned channels, unsigned pre_skip)
{
    uint8_t head[19] = "OpusHead";
    head[8] = 1;
    head[9] = (uint8_t)channels;
    put_le(head + 10, pre_skip, 2);
    put_le(head + 12, 48000, 4);
    ogg_packet_pages(ogg, head, sizeof(head), OGG_BOS, 0);
}

// `pages` pages of two silent packets each, the first ending at `first_granule`.
static void opus_audio(ogg_writer_t *ogg, unsigned pages, int64_t first_granule)
{
    static const uint8_t lacing[2] = {1, 1};
    static const uint8_t body[2] = {TOC_20_MS, TOC_20_MS};
    for (unsigned i = 0; i < pages; i++) {
        ogg_page(ogg, i + 1 == pages ? OGG_EOS : 0, first_granule + 2 * PACKET_FRAMES * i,
                 lacing, 2, body, 2);
    }
}

// One stream of `pages` audio pages, appended to what `built` holds.
static size_t opus_link(size_t at, unsigned pages, uint8_t serial_flags)
{
    static const uint8_t tags[16] = "OpusTags";
    ogg_writer_t ogg = {.data = built, .len = at, .serial = 7};
    opus_head(&ogg, 2, 0);
    ogg_packet_pages(&ogg, tags, sizeof(tags), 0, 0);
    if (serial_flags == OGG_EOS) {
        opus_audio(&ogg, pages, 2 * PACKET_FRAMES);
    } else { // cut off before the page that ends it
        static const uint8_t lacing[2] = {1, 1};
        static const uint8_t body[2] = {TOC_20_MS, TOC_20_MS};
        for (unsigned i = 0; i < pages; i++) {
            ogg_page(&ogg, 0, 2 * PACKET_FRAMES * (i + 1), lacing, 2, body, 2);
        }
    }
    return ogg.len;
}

// Chained streams that number their pages alike: every seek stays in the first,
// whatever the last page of the file says about lengths.
static void test_seeks_stay_in_the_first_of_streams_chained_under_one_serial(void)
{
    const unsigned lengths[][2] = {{20, 5}, {5, 40}, {20, 20}, {18, 3}};
    for (size_t c = 0; c < sizeof(lengths) / sizeof(lengths[0]); c++) {
        const size_t len = opus_link(opus_link(0, lengths[c][0], OGG_EOS), lengths[c][1], OGG_EOS);
        const uint64_t first = 2 * PACKET_FRAMES * lengths[c][0];
        aka_codec_t *codec = opened(built, len, "opus");
        const uint64_t targets[] = {first - 1, 0, first / 2, first, first + 5000, UINT32_MAX,
                                    1000, first - 3000};
        for (size_t t = 0; t < sizeof(targets) / sizeof(targets[0]); t++) {
            uint64_t got = 0;
            const uint64_t expected = targets[t] < first ? targets[t] : first;
            TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, targets[t], &got));
            TEST_ASSERT_EQUAL_UINT64(expected, got);
            esp_err_t err = ESP_OK;
            TEST_ASSERT_EQUAL_UINT64(first - expected, drain(codec, out, 1000, &err));
            TEST_ASSERT_EQUAL_INT(ESP_OK, err);
        }
        aka_codec_close(codec);
    }
}

// The first stream has lost the page that ends it: still no seek into the second.
static void test_a_chain_without_an_end_page_is_not_seeked_across(void)
{
    const size_t len = opus_link(opus_link(0, 20, 0), 30, OGG_EOS);
    const uint64_t first = 2 * PACKET_FRAMES * 20;
    aka_codec_t *codec = opened(built, len, "opus");
    uint64_t got = 0;
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, aka_codec_seek(codec, first + 5000, &got));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, first / 2, &got));
    TEST_ASSERT_EQUAL_UINT64(first / 2, got);
    aka_codec_close(codec);
}

// The same with real audio: what comes out is what is at that place.
static void test_seeks_in_a_file_appended_to_itself_give_its_audio(void)
{
    memcpy(built, vorbis_ogg, sizeof(vorbis_ogg));
    memcpy(built + sizeof(vorbis_ogg), vorbis_ogg, sizeof(vorbis_ogg));
    size_t frames = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, decode(vorbis_ogg, sizeof(vorbis_ogg), "ogg", &frames, NULL));
    memcpy(again, out, frames * 2 * sizeof(*out));
    aka_codec_t *codec = opened(built, 2 * sizeof(vorbis_ogg), "ogg");
    for (uint64_t target = 0; target < 2 * VORBIS_FRAMES; target += 977) {
        uint64_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, target, &got));
        TEST_ASSERT_EQUAL_UINT64(target < VORBIS_FRAMES ? target : VORBIS_FRAMES, got);
        esp_err_t err = ESP_OK;
        const size_t left = drain(codec, out, 1000, &err);
        TEST_ASSERT_EQUAL_UINT64(VORBIS_FRAMES - got, left);
        if (left > 0) {
            TEST_ASSERT_EQUAL_INT32_ARRAY(again + 2 * got, out, left * 2);
        }
    }
    aka_codec_close(codec);
}

// Comments with pictures run to many pages; they are passed over.
static void test_large_comments_and_packets_over_pages(void)
{
    static uint8_t tags[300 * 1024] = "OpusTags";
    ogg_writer_t ogg = {.data = built, .serial = 7};
    opus_head(&ogg, 2, 0);
    ogg_packet_pages(&ogg, tags, sizeof(tags), 0, 0);
    // A 20 ms packet made 70000 bytes long with padding: two pages.
    static uint8_t padded[70000] = {TOC_20_MS | 3, 0x41};
    const size_t padding = sizeof(padded) - 2 - 276; // 275 bytes say how much
    memset(padded + 2, 255, 274);
    padded[2 + 274] = (uint8_t)(padding - 274 * 254);
    ogg_packet_pages(&ogg, padded, sizeof(padded), 0, PACKET_FRAMES);
    ogg_packet_pages(&ogg, padded, sizeof(padded), OGG_EOS, 2 * PACKET_FRAMES);
    size_t frames = 0;
    aka_codec_info_t info;
    TEST_ASSERT_EQUAL_INT(ESP_OK, decode(built, ogg.len, "opus", &frames, &info));
    TEST_ASSERT_EQUAL_UINT(2 * PACKET_FRAMES, frames);
    TEST_ASSERT_EQUAL_UINT(2 * PACKET_FRAMES, info.total_frames);
}

static void test_granule_positions_say_where_a_stream_starts_and_ends(void)
{
    static const uint8_t tags[16] = "OpusTags";
    const struct {
        int64_t first_granule;
        size_t frames;
    } cases[] = {
        {2 * PACKET_FRAMES, 20 * PACKET_FRAMES},         // from 0
        {100000, 20 * PACKET_FRAMES},                    // cut out of a longer one
        {1000, 20 * PACKET_FRAMES - 920},                // 920 frames before 0
    };
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        ogg_writer_t ogg = {.data = built, .serial = 7};
        opus_head(&ogg, 2, 0);
        ogg_packet_pages(&ogg, tags, sizeof(tags), 0, 0);
        opus_audio(&ogg, 10, cases[c].first_granule);
        size_t frames = 0;
        aka_codec_info_t info;
        TEST_ASSERT_EQUAL_INT(ESP_OK, decode(built, ogg.len, "opus", &frames, &info));
        TEST_ASSERT_EQUAL_UINT(cases[c].frames, frames);
        TEST_ASSERT_EQUAL_UINT(cases[c].frames, info.total_frames);
        aka_codec_t *codec = opened(built, ogg.len, "opus");
        uint64_t got = 0;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_seek(codec, 15000, &got));
        TEST_ASSERT_EQUAL_UINT64(15000, got);
        esp_err_t err = ESP_OK;
        TEST_ASSERT_EQUAL_UINT(cases[c].frames - 15000, drain(codec, out, 1000, &err));
        aka_codec_close(codec);
    }
}

// Every "OggS" here announces a page of 64 KB that its checksum then refutes.
static void test_a_file_full_of_false_pages_is_given_up_on(void)
{
    static uint8_t header[27 + 255] = "OggS";
    header[26] = 255;
    memset(header + 27, 255, 255);
    // No page ends the stream, so its length is looked for behind the audio.
    size_t len = opus_link(0, 20, 0);
    for (unsigned i = 0; i < 450; i++) {
        memcpy(built + len, header, sizeof(header));
        len += sizeof(header);
    }
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_FAIL,
                          aka_codec_open_src(memory(built, len, true), "opus", &codec));
}

// libopus decodes each stream into one buffer, which has to hold 120 ms.
static void test_long_packets_of_several_streams(void)
{
    // Mapping family 1: two channels, two mono streams.
    static const uint8_t head[23] = {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, 2, 0, 0,
                                     0x80, 0xbb, 0, 0, 0, 0, 1, 2, 0, 0, 1};
    static const uint8_t tags[16] = "OpusTags";
    // Six silent mono frames of 20 ms for each; the first says where it ends.
    static const uint8_t packet[] = {0xfb, 0x06, 0x00, 0xfb, 0x06};
    ogg_writer_t ogg = {.data = built, .serial = 7};
    ogg_packet_pages(&ogg, head, sizeof(head), OGG_BOS, 0);
    ogg_packet_pages(&ogg, tags, sizeof(tags), 0, 0);
    ogg_packet_pages(&ogg, packet, sizeof(packet), 0, 6 * PACKET_FRAMES);
    ogg_packet_pages(&ogg, packet, sizeof(packet), OGG_EOS, 12 * PACKET_FRAMES);
    size_t frames = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, decode(built, ogg.len, "opus", &frames, NULL));
    TEST_ASSERT_EQUAL_UINT(12 * PACKET_FRAMES, frames);
}

// Another stream's pages between ours, as a file with video or a skeleton has.
static void test_other_streams_are_passed_over(void)
{
    static const uint8_t tags[16] = "OpusTags";
    static const uint8_t other[16] = "\x80theora";
    ogg_writer_t video = {.data = built, .serial = 1};
    ogg_packet_pages(&video, other, sizeof(other), OGG_BOS, 0);
    ogg_writer_t audio = {.data = built, .len = video.len, .serial = 2};
    opus_head(&audio, 1, 0);
    video.len = audio.len;
    ogg_packet_pages(&video, other, sizeof(other), 0, 0);
    audio.len = video.len;
    ogg_packet_pages(&audio, tags, sizeof(tags), 0, 0);
    video.len = audio.len;
    ogg_packet_pages(&video, other, sizeof(other), 0, 9);
    audio.len = video.len;
    opus_audio(&audio, 3, 2 * PACKET_FRAMES);
    size_t frames = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, decode(built, audio.len, "ogg", &frames, NULL));
    TEST_ASSERT_EQUAL_UINT(6 * PACKET_FRAMES, frames);

    // Nothing that we decode.
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED,
                          decode(built, 27 + 1 + sizeof(other), "ogg", &frames, NULL));
}

// Tremor keeps an entry on the stack for every code word of such a partition,
// and divides by the dimensions of a book.
static void test_setup_headers_that_would_crash_are_refused(void)
{
    const struct {
        unsigned dimensions;
        unsigned grouping;
        esp_err_t expected;
    } cases[] = {
        {1, 32, ESP_OK}, // the hand-made headers are good ones otherwise
        {1, 512, ESP_OK},
        {1, 4096, ESP_ERR_NOT_SUPPORTED},
        {8, 4096, ESP_OK},
        {0, 32, ESP_FAIL},
    };
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        const size_t len = vorbis_stream(built, cases[c].dimensions, cases[c].grouping);
        aka_codec_t *codec = NULL;
        const esp_err_t err = aka_codec_open_src(memory(built, len, true), "ogg", &codec);
        char which[32];
        snprintf(which, sizeof(which), "case %zu", c);
        TEST_ASSERT_EQUAL_INT_MESSAGE(cases[c].expected, err, which);
        aka_codec_close(codec);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_truncated_stream_decodes_up_to_the_cut);
    RUN_TEST(test_every_cut_ends);
    RUN_TEST(test_a_damaged_page_is_an_error_not_a_gap);
    RUN_TEST(test_seeking_into_damaged_data_is_an_error);
    RUN_TEST(test_seeking_past_a_cut_is_truncated);
    RUN_TEST(test_damaged_or_missing_flac_frames_are_errors);
    RUN_TEST(test_only_the_first_of_chained_streams_plays);
    RUN_TEST(test_seeks_stay_in_the_first_of_streams_chained_under_one_serial);
    RUN_TEST(test_a_chain_without_an_end_page_is_not_seeked_across);
    RUN_TEST(test_seeks_in_a_file_appended_to_itself_give_its_audio);
    RUN_TEST(test_large_comments_and_packets_over_pages);
    RUN_TEST(test_granule_positions_say_where_a_stream_starts_and_ends);
    RUN_TEST(test_a_file_full_of_false_pages_is_given_up_on);
    RUN_TEST(test_long_packets_of_several_streams);
    RUN_TEST(test_other_streams_are_passed_over);
    RUN_TEST(test_setup_headers_that_would_crash_are_refused);
    return UNITY_END();
}
