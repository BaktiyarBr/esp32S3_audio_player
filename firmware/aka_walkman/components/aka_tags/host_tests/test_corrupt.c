// Damaged tag blocks and pictures that are too big: what could be read stays,
// and nothing crashes.
#include <string.h>
#include <unistd.h>

#include "aka_jpeg_priv.h"
#include "aka_tags.h"
#include "aka_tags_report.h"
#include "esp_heap_caps.h"
#include "images.h"
#include "tag_files.h"
#include "unity.h"

#define MB (1024 * 1024)

static blob_t frames;
static blob_t block;
static blob_t file;
static aka_tags_t tags;
static char report[2048];

void setUp(void)
{
    frames.len = 0;
    block.len = 0;
    file.len = 0;
    aka_test_psram_limit = SIZE_MAX;
}

void tearDown(void) {}

// What the `tags` command would print for the file.
static const char *report_of(const char *path)
{
    FILE *out = tmpfile();
    TEST_ASSERT_NOT_NULL(out);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_tags_report(path, out));
    rewind(out);
    report[fread(report, 1, sizeof(report) - 1, out)] = '\0';
    fclose(out);
    return report;
}

static void assert_line(const char *line)
{
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(report, line), report);
}

static void test_id3_frame_larger_than_the_tag(void)
{
    put_string(&frames, 3, "TIT2", "Kept");
    put_frame(&frames, 3, "TPE1", 0, "\0x", 2, 100000);
    put_id3v2(&file, 3, 0, &frames);

    report_of(save("t.mp3", &file));

    assert_line("tags: title=Kept artist= album= track=0/0 year= genre=\n");
    assert_line("tags: warn corrupt\n");
    assert_line("cover: none\n");
}

static void test_tag_cut_off_by_the_end_of_the_file(void)
{
    put_string(&frames, 4, "TIT2", "Kept");
    put_string(&frames, 4, "TPE1", "Lost in the cut");
    put_id3v2(&file, 4, 0, &frames);
    file.len -= 6;

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_tags_read(save("t.mp3", &file), &tags));

    TEST_ASSERT_EQUAL_STRING("Kept", tags.title);
    TEST_ASSERT_TRUE(tags.corrupt);
}

static void test_vorbis_comment_longer_than_its_block(void)
{
    const char *const comments[] = {"TITLE=Kept", "ARTIST=x"};
    put_comments(&block, comments, 2);
    block.data[block.len - 12] = 0xf0; // the second length
    put(&file, "fLaC", 4);
    put_flac_block(&file, 4, true, (uint32_t)block.len);
    put(&file, block.data, block.len);

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_tags_read(save("t.flac", &file), &tags));

    TEST_ASSERT_EQUAL_STRING("Kept", tags.title);
    TEST_ASSERT_TRUE(tags.corrupt);
}

static void test_bad_mp4_and_ape_sizes(void)
{
    put_atom(&file, "ftyp", "M4A \0\0\0\0", 8);
    put_be(&file, 1000, 4);
    put(&file, "moov", 4);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_tags_read(save("t.m4a", &file), &tags));
    TEST_ASSERT_TRUE(tags.corrupt);

    const char *const items[][2] = {{"Title", "x"}};
    file.len = 0;
    put_ape(&file, items, 1);
    file.data[file.len - 20] = 0xff; // the tag size
    file.data[file.len - 19] = 0xff;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_tags_read(save("t.wv", &file), &tags));
    TEST_ASSERT_TRUE(tags.corrupt);
}

static void test_flac_picture_of_9_mb(void)
{
    put(&file, "fLaC", 4);
    put_flac_picture(&block, "\xff\xd8", 2, 9 * MB);
    put_flac_block(&file, 6, true, (uint32_t)block.len);
    put(&file, block.data, block.len);

    report_of(save("t.flac", &file));

    assert_line("cover: too large\n");
    TEST_ASSERT_NULL(strstr(report, "cover: src="));
}

// An MP3 with the bytes as its embedded cover.
static const char *with_cover(const void *picture, size_t len)
{
    frames.len = 0;
    file.len = 0;
    put_apic(&frames, 3, 3, picture, len);
    put_id3v2(&file, 3, 0, &frames);
    return save("t.mp3", &file);
}

// SOI, a frame header of the given size, EOI.
static const char *jpeg_header(uint8_t marker, unsigned side)
{
    static blob_t jpeg;
    jpeg.len = 0;
    put(&jpeg, "\xff\xd8\xff", 3);
    put_be(&jpeg, marker, 1);
    put(&jpeg, "\x00\x11\x08", 3);
    put_be(&jpeg, side, 2);
    put_be(&jpeg, side, 2);
    put(&jpeg, "\x03\x01\x22\x00\x02\x11\x01\x03\x11\x01\xff\xd9", 12);
    return with_cover(jpeg.data, jpeg.len);
}

static void test_progressive_jpeg_of_2000_x_2000(void)
{
    report_of(jpeg_header(0xc2, 2000));

    assert_line("cover: too large\n");
}

static void test_pixel_limits(void)
{
    report_of(jpeg_header(0xc0, 4001));
    assert_line("cover: too large\n");
    // Within the limit, a header alone is just damaged.
    report_of(jpeg_header(0xc0, 4000));
    assert_line("cover: none\n");

    const uint8_t png[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0,    0, 0,
                           13,   'I', 'H', 'D', 'R',  0,    0,    0x05, 0xdd, 0, 0,
                           0,    1,   8,   0,   0,    0,    0,    0,    0,    0, 0};
    report_of(with_cover(png, sizeof(png)));
    assert_line("cover: too large\n");
}

static void test_folder_file_over_8_mb(void)
{
    put(&file, "audio", 5);
    const char *path = save("plain.mp3", &file);
    static blob_t jpeg;
    jpeg.len = 0;
    put(&jpeg, images[0].data, images[0].len);
    save("front.jpg", &jpeg);
    TEST_ASSERT_EQUAL_INT(0, truncate("./front.jpg", 8 * MB + 1));

    report_of("./plain.mp3");
    TEST_ASSERT_EQUAL_INT(0, unlink("./front.jpg"));

    TEST_ASSERT_NOT_NULL(path);
    assert_line("cover: too large\n");
}

static void test_no_room_in_psram_for_a_progressive_jpeg(void)
{
    const image_t *progressive = NULL;
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        progressive = strcmp(images[i].name, "jpeg_progressive") == 0 ? &images[i] : progressive;
    }
    TEST_ASSERT_NOT_NULL(progressive);
    const char *path = with_cover(progressive->data, progressive->len);
    aka_test_psram_limit = 20000;

    report_of(path);

    assert_line("cover: too large\n");
}

static void test_mp4_large_size_cut_off_by_the_parent_atom(void)
{
    static blob_t ilst;
    ilst.len = 0;
    // A data atom that says its size has 64 bits, with no room for them.
    put_atom(&ilst, "\251nam", "\0\0\0\1data", 8);
    put_atom(&ilst, "free", "\0\0\0\1\0\0\0\0Outside", 15);
    put_mp4(&file, &ilst);

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_tags_read(save("t.m4a", &file), &tags));

    TEST_ASSERT_EQUAL_STRING("", tags.title);
    TEST_ASSERT_TRUE(tags.corrupt);
}

static void test_jpeg_dc_values_that_run_away(void)
{
    static const uint8_t quant_marker[] = {0xff, 0xd8, 0xff, 0xdb, 0x00, 0x43, 0x00};
    // A 16 x 8 grey picture: one code each, DC of 15 bits and end of block.
    static const uint8_t rest[] =
        {
            0xff, 0xc0, 0x00, 0x0b, 0x08, 0x00, 0x08, 0x00, 0x10, 0x01, 0x01, 0x11, 0x00,
            0xff, 0xc4, 0x00, 0x14, 0x00, 1,    0,    0,    0,    0,    0,    0,    0,
            0,    0,    0,    0,    0,    0,    0,    0,    0x0f, 0xff, 0xc4, 0x00, 0x14,
            0x10, 1,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
            0,    0,    0,    0,    0x00, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00,
            0x3f, 0x00, 0x7f, 0xff, 0x00, 0x3f, 0xff, 0x00, 0xbf, // two blocks of +32767
            0xff, 0xd9,
    };
    static blob_t jpeg;
    jpeg.len = 0;
    put(&jpeg, quant_marker, sizeof(quant_marker));
    for (int i = 0; i < 64; i++) {
        put(&jpeg, "\x01", 1);
    }
    put(&jpeg, rest, sizeof(rest));

    report_of(with_cover(jpeg.data, jpeg.len));

    assert_line("cover: none\n");
}

static void test_idct_of_huge_coefficients_does_not_wrap(void)
{
    int16_t block[64];
    uint16_t quant[64];
    uint8_t out[64];
    for (int i = 0; i < 64; i++) {
        block[i] = INT16_MAX;
        quant[i] = UINT16_MAX;
    }
    // All terms add up in the first sample, far past white.
    for (int size = 8; size > 1; size /= 2) {
        aka_jpeg_idct(block, quant, size, out);
        TEST_ASSERT_EQUAL_UINT8(255, out[0]);
    }
}

// Every cut and many single damaged bytes of a file with tags and a cover.
static void damage(const char *name, const blob_t *good)
{
    static blob_t bad;
    aka_tags_cover_t cover;
    uint32_t random = 1;
    for (int round = 0; round < 600; round++) {
        bad = *good;
        random = random * 1103515245u + 12345u;
        if (round % 2 == 0) {
            bad.len = random % good->len;
        } else {
            bad.data[random % good->len] = (uint8_t)(random >> 24);
            bad.data[(random >> 8) % good->len] = 0xff;
        }
        const char *path = save(name, &bad);
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_tags_read(path, &tags));
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_tags_cover(path, &tags, &cover));
    }
}

static void test_damaged_files_do_not_crash(void)
{
    const char *const comments[] = {"TITLE=x", "ARTIST=y"};
    put_string(&frames, 4, "TIT2", "x");
    put_apic(&frames, 4, 3, images[0].data, images[0].len);
    put_id3v2(&file, 4, 0, &frames);
    damage("t.mp3", &file);

    file.len = 0;
    put_ogg_packet(&file, 1, "\x01vorbis-identification", 22, 255);
    put(&block, "\x03vorbis", 7);
    put_comments(&block, comments, 2);
    put_ogg_packet(&file, 1, block.data, block.len, 1);
    damage("t.ogg", &file);

    static blob_t ilst;
    ilst.len = 0;
    put_item(&ilst, "\251nam", 1, "x", 1);
    put_item(&ilst, "covr", 14, images[6].data, images[6].len);
    file.len = 0;
    put_mp4(&file, &ilst);
    damage("t.m4a", &file);
}

int main(void)
{
    enter_folder("aka_tags_corrupt");
    UNITY_BEGIN();
    RUN_TEST(test_id3_frame_larger_than_the_tag);
    RUN_TEST(test_tag_cut_off_by_the_end_of_the_file);
    RUN_TEST(test_vorbis_comment_longer_than_its_block);
    RUN_TEST(test_bad_mp4_and_ape_sizes);
    RUN_TEST(test_flac_picture_of_9_mb);
    RUN_TEST(test_progressive_jpeg_of_2000_x_2000);
    RUN_TEST(test_pixel_limits);
    RUN_TEST(test_folder_file_over_8_mb);
    RUN_TEST(test_no_room_in_psram_for_a_progressive_jpeg);
    RUN_TEST(test_mp4_large_size_cut_off_by_the_parent_atom);
    RUN_TEST(test_jpeg_dc_values_that_run_away);
    RUN_TEST(test_idct_of_huge_coefficients_does_not_wrap);
    RUN_TEST(test_damaged_files_do_not_crash);
    return UNITY_END();
}
