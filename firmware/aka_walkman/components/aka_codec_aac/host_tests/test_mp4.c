// The "moov" parser on boxes built by hand: tables, edit list, track choice and
// sizes that do not add up.
#include <stdlib.h>
#include <string.h>

#include "aka_alac.h"
#include "aka_mp4.h"
#include "unity.h"

#define BOX_BYTES 4096

typedef struct {
    uint8_t data[BOX_BYTES];
    size_t len;
} box_t;

static box_t moov;

void setUp(void)
{
    moov.len = 0;
}

void tearDown(void) {}

static void put(box_t *box, const void *bytes, size_t len)
{
    TEST_ASSERT_TRUE(box->len + len <= BOX_BYTES);
    memcpy(box->data + box->len, bytes, len);
    box->len += len;
}

static void put32(box_t *box, uint32_t value)
{
    const uint8_t bytes[4] = {value >> 24, value >> 16, value >> 8, value};
    put(box, bytes, sizeof(bytes));
}

// Starts a box and returns where its size goes; close_box() fills it in.
static size_t open_box(box_t *box, const char *type)
{
    const size_t at = box->len;
    put32(box, 0);
    put(box, type, 4);
    return at;
}

static void close_box(box_t *box, size_t at)
{
    const uint32_t size = (uint32_t)(box->len - at);
    const uint8_t bytes[4] = {size >> 24, size >> 16, size >> 8, size};
    memcpy(box->data + at, bytes, sizeof(bytes));
}

// A box of 32-bit words, the first of which are usually version and flags.
static void words(box_t *box, const char *type, const uint32_t *values, size_t count)
{
    const size_t at = open_box(box, type);
    for (size_t i = 0; i < count; i++) {
        put32(box, values[i]);
    }
    close_box(box, at);
}

#define WORDS(box, type, ...)                                                        \
    words(box, type, (const uint32_t[]){__VA_ARGS__},                                \
          sizeof((const uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t))

static const uint8_t cookie[AKA_ALAC_COOKIE_BYTES] = {
    0, 0, 0x10, 0, 0, 16, 40, 10, 14, 2, 0, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xac, 0x44};

static void put_alac_stsd(box_t *box)
{
    const size_t stsd = open_box(box, "stsd");
    put32(box, 0);
    put32(box, 1);
    const size_t entry = open_box(box, "alac");
    static const uint8_t fields[28] = {0};
    put(box, fields, sizeof(fields));
    const size_t config = open_box(box, "alac");
    put32(box, 0);
    put(box, cookie, sizeof(cookie));
    close_box(box, config);
    close_box(box, entry);
    close_box(box, stsd);
}

typedef struct {
    const char *handler;  // "soun"
    const char *sizes;    // "stsz"
    const char *offsets;  // "stco" or "co64"
    uint32_t sample_count;
} track_options_t;

// A track of 7 samples of sizes 10 to 16 in chunks of 3, 3 and 1.
static void put_trak(box_t *box, track_options_t options)
{
    const size_t trak = open_box(box, "trak");
    const size_t edts = open_box(box, "edts");
    // An empty edit, then the media from 1024 on for 5000 movie units.
    WORDS(box, "elst", 0, 2, 100, 0xffffffffu, 0x10000, 5000, 1024, 0x10000);
    close_box(box, edts);
    const size_t mdia = open_box(box, "mdia");
    WORDS(box, "mdhd", 0, 0, 0, 44100, 28672, 0);
    const size_t hdlr = open_box(box, "hdlr");
    put32(box, 0);
    put32(box, 0);
    put(box, options.handler, 4);
    close_box(box, hdlr);
    const size_t minf = open_box(box, "minf");
    const size_t stbl = open_box(box, "stbl");
    put_alac_stsd(box);
    WORDS(box, "stts", 0, 2, 6, 4096, 1, 100);
    WORDS(box, "stsc", 0, 2, 1, 3, 1, 3, 1, 1);
    words(box, options.sizes,
          (const uint32_t[]){0, 0, options.sample_count, 10, 11, 12, 13, 14, 15, 16}, 10);
    if (strcmp(options.offsets, "co64") == 0) {
        WORDS(box, "co64", 0, 3, 1, 1000, 1, 2000, 1, 3000);
    } else {
        WORDS(box, "stco", 0, 3, 1000, 2000, 3000);
    }
    close_box(box, stbl);
    close_box(box, minf);
    close_box(box, mdia);
    close_box(box, trak);
}

static track_options_t usual(void)
{
    return (track_options_t){
        .handler = "soun", .sizes = "stsz", .offsets = "stco", .sample_count = 7};
}

static void put_mvhd(box_t *box)
{
    WORDS(box, "mvhd", 0, 0, 0, 1000, 0);
}

static void test_tables_and_edit_list(void)
{
    put_mvhd(&moov);
    put_trak(&moov, usual());
    aka_mp4_track_t track;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_aac_mp4_parse(moov.data, moov.len, &track));
    TEST_ASSERT_EQUAL_INT(AKA_MP4_ALAC, track.codec);
    TEST_ASSERT_EQUAL_MEMORY(cookie, track.config, sizeof(cookie));
    TEST_ASSERT_EQUAL_UINT32(1000, track.movie_timescale);
    TEST_ASSERT_EQUAL_UINT32(44100, track.media_timescale);
    TEST_ASSERT_TRUE(track.has_edit);
    TEST_ASSERT_EQUAL_UINT64(1024, track.edit_media_time);
    TEST_ASSERT_EQUAL_UINT64(5000, track.edit_duration);
    TEST_ASSERT_EQUAL_UINT64(6 * 4096 + 100, aka_aac_mp4_duration(&track));
    TEST_ASSERT_EQUAL_UINT32(7, track.sample_count);
}

static void assert_walk(const aka_mp4_track_t *track, uint64_t base)
{
    static const uint64_t offsets[] = {1000, 1010, 1021, 2000, 2013, 2027, 3000};
    aka_mp4_cursor_t cursor;
    for (uint32_t from = 0; from <= 7; from++) {
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_aac_mp4_cursor_seek(track, &cursor, from));
        for (uint32_t i = from; i < 7; i++) {
            uint64_t offset = 0;
            uint32_t size = 0;
            TEST_ASSERT_EQUAL_INT(ESP_OK, aka_aac_mp4_cursor_next(track, &cursor, &offset, &size));
            TEST_ASSERT_EQUAL_UINT64(base * (i / 3 + 1) + offsets[i], offset);
            TEST_ASSERT_EQUAL_UINT32(10 + i, size);
        }
        uint64_t offset = 0;
        uint32_t size = 1;
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_aac_mp4_cursor_next(track, &cursor, &offset, &size));
        TEST_ASSERT_EQUAL_UINT32(0, size);
    }
}

static void test_cursor_walks_and_jumps_through_the_chunks(void)
{
    put_trak(&moov, usual());
    aka_mp4_track_t track;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_aac_mp4_parse(moov.data, moov.len, &track));
    assert_walk(&track, 0);
}

static void test_64_bit_chunk_offsets(void)
{
    track_options_t options = usual();
    options.offsets = "co64";
    put_trak(&moov, options);
    aka_mp4_track_t track;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_aac_mp4_parse(moov.data, moov.len, &track));
    // Each offset is 2^32 plus the value of stco's.
    aka_mp4_cursor_t cursor;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_aac_mp4_cursor_seek(&track, &cursor, 3));
    uint64_t offset = 0;
    uint32_t size = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_aac_mp4_cursor_next(&track, &cursor, &offset, &size));
    TEST_ASSERT_EQUAL_UINT64((1ULL << 32) + 2000, offset);
}

// No table holds the sizes, so nothing but the file says how many samples there
// are: the seek must not take time for each one.
static void test_a_seek_over_billions_of_samples_of_one_size(void)
{
    static const uint8_t one_chunk_of_all[] = {0, 0, 0, 1, 0xff, 0xff, 0xff, 0xff, 0, 0, 0, 1};
    static const uint8_t chunk_at_100[] = {0, 0, 0, 100};
    const aka_mp4_track_t track = {
        .stsc = one_chunk_of_all,
        .stsc_count = 1,
        .sample_size = 200000,
        .sample_count = UINT32_MAX,
        .chunks = chunk_at_100,
        .chunk_count = 1,
    };
    aka_mp4_cursor_t cursor;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_aac_mp4_cursor_seek(&track, &cursor, UINT32_MAX - 1));
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX - 1, cursor.sample);
    TEST_ASSERT_EQUAL_UINT64(100 + (uint64_t)(UINT32_MAX - 1) * 200000, cursor.offset);
}

static void test_the_sound_track_is_chosen_over_video(void)
{
    track_options_t video = usual();
    video.handler = "vide";
    put_trak(&moov, video);
    put_trak(&moov, usual());
    aka_mp4_track_t track;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_aac_mp4_parse(moov.data, moov.len, &track));
}

static esp_err_t parse_one(track_options_t options)
{
    moov.len = 0;
    put_trak(&moov, options);
    aka_mp4_track_t track;
    return aka_aac_mp4_parse(moov.data, moov.len, &track);
}

static void test_what_is_not_supported_or_does_not_add_up(void)
{
    track_options_t options = usual();
    options.handler = "vide";
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, parse_one(options));
    options = usual();
    options.sizes = "stz2";
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, parse_one(options));
    options = usual();
    options.sample_count = 0; // a fragmented file
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, parse_one(options));
    options.sample_count = 8; // more than the box holds
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, parse_one(options));
    options.sample_count = 0x40000000;
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, parse_one(options));
}

static void test_empty_random_and_halved_boxes(void)
{
    aka_mp4_track_t track;
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, aka_aac_mp4_parse(moov.data, 0, &track));
    put_trak(&moov, usual());
    for (size_t len = 1; len < moov.len; len++) {
        // A buffer of exactly this length, so that a read past it shows.
        uint8_t *part = malloc(len);
        memcpy(part, moov.data, len);
        TEST_ASSERT_NOT_EQUAL(ESP_OK, aka_aac_mp4_parse(part, len, &track));
        free(part);
    }
    srand(1);
    for (size_t i = 0; i < BOX_BYTES; i++) {
        moov.data[i] = (uint8_t)rand();
    }
    TEST_ASSERT_NOT_EQUAL(ESP_OK, aka_aac_mp4_parse(moov.data, BOX_BYTES, &track));
}

static void test_alac_cookie_is_checked(void)
{
    aka_alac_config_t config;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_alac_config(cookie, sizeof(cookie), &config));
    TEST_ASSERT_EQUAL_UINT32(4096, config.frame_length);
    TEST_ASSERT_EQUAL_UINT32(44100, config.sample_rate);
    TEST_ASSERT_EQUAL_UINT8(16, config.bit_depth);
    TEST_ASSERT_EQUAL_UINT8(2, config.channels);
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, aka_alac_config(cookie, sizeof(cookie) - 1, &config));
    // Frame length, version, bit depth, kb, channels, sample rate.
    static const struct {
        int at;
        uint8_t value;
    } bad[] = {{0, 1}, {4, 1}, {5, 17}, {8, 0}, {8, 15}, {9, 0}, {9, 9}};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        uint8_t changed[AKA_ALAC_COOKIE_BYTES];
        memcpy(changed, cookie, sizeof(changed));
        changed[bad[i].at] = bad[i].value;
        TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED,
                              aka_alac_config(changed, sizeof(changed), &config));
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_tables_and_edit_list);
    RUN_TEST(test_cursor_walks_and_jumps_through_the_chunks);
    RUN_TEST(test_64_bit_chunk_offsets);
    RUN_TEST(test_a_seek_over_billions_of_samples_of_one_size);
    RUN_TEST(test_the_sound_track_is_chosen_over_video);
    RUN_TEST(test_what_is_not_supported_or_does_not_add_up);
    RUN_TEST(test_empty_random_and_halved_boxes);
    RUN_TEST(test_alac_cookie_is_checked);
    return UNITY_END();
}
