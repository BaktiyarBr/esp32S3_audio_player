// Cover thumbnails: the pixels against tools/dither_ref.py, where the picture
// comes from, and what the `tags` command prints.
#include <string.h>
#include <unistd.h>

#include "aka_tags.h"
#include "aka_tags_report.h"
#include "images.h"
#include "tag_files.h"
#include "unity.h"

#define IMAGES (sizeof(images) / sizeof(images[0]))

static blob_t frames;
static blob_t file;
static aka_tags_t tags;
static aka_tags_cover_t cover;

void setUp(void)
{
    frames.len = 0;
    file.len = 0;
}

void tearDown(void) {}

static void write_picture(const char *name, const image_t *image)
{
    static blob_t picture;
    picture.len = 0;
    put(&picture, image->data, image->len);
    save(name, &picture);
}

static const image_t *image_named(const char *name)
{
    for (size_t i = 0; i < IMAGES; i++) {
        if (strcmp(images[i].name, name) == 0) {
            return &images[i];
        }
    }
    TEST_FAIL_MESSAGE(name);
    return NULL;
}

// A track with `embedded` as its cover, or without one.
static void read_cover(const image_t *embedded)
{
    frames.len = 0;
    file.len = 0;
    put_string(&frames, 3, "TIT2", "Song");
    if (embedded != NULL) {
        put_apic(&frames, 3, 3, embedded->data, embedded->len);
    }
    put_id3v2(&file, 3, 0, &frames);
    const char *path = save("t.mp3", &file);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_tags_read(path, &tags));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_tags_cover("./t.mp3", &tags, &cover));
}

static void test_thumbnails_match_the_reference(void)
{
    for (size_t i = 0; i < IMAGES; i++) {
        read_cover(&images[i]);

        TEST_ASSERT_EQUAL_INT_MESSAGE(AKA_TAGS_COVER_EMBEDDED, cover.source, images[i].name);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(images[i].crc32, cover.crc32, images[i].name);
    }
}

static void test_bars_are_black(void)
{
    read_cover(image_named("png_small")); // 5 x 21: 8 pixels wide on the display

    for (int row = 0; row < AKA_TAGS_COVER_SIDE; row++) {
        TEST_ASSERT_EQUAL_HEX8(0xff, cover.bits[row * 4]);
        TEST_ASSERT_EQUAL_HEX8(0xff, cover.bits[row * 4 + 3]);
    }
}

static void test_folder_pictures_in_order(void)
{
    const char *const names[] = {"cover.jpg", "cover.png", "folder.jpg",
                                 "folder.png", "front.jpg", "front.png"};
    const image_t *jpeg = image_named("jpeg_420");
    const image_t *png = image_named("png_rgb");
    for (int i = 0; i < 6; i++) {
        write_picture(names[i], i % 2 == 0 ? jpeg : png);
    }
    for (int i = 0; i < 6; i++) {
        read_cover(NULL);

        TEST_ASSERT_EQUAL_INT_MESSAGE(AKA_TAGS_COVER_FOLDER, cover.source, names[i]);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE((i % 2 == 0 ? jpeg : png)->crc32, cover.crc32,
                                        names[i]);
        TEST_ASSERT_EQUAL_INT(0, unlink(names[i]));
    }
    read_cover(NULL);
    TEST_ASSERT_EQUAL_INT(AKA_TAGS_COVER_NONE, cover.source);
}

static void test_embedded_wins_and_a_broken_one_falls_back(void)
{
    write_picture("folder.png", image_named("png_rgb"));

    read_cover(image_named("jpeg_420"));
    TEST_ASSERT_EQUAL_INT(AKA_TAGS_COVER_EMBEDDED, cover.source);

    const image_t broken = {"broken", (const uint8_t *)"not a picture", 13, 0};
    read_cover(&broken);
    TEST_ASSERT_EQUAL_INT(AKA_TAGS_COVER_FOLDER, cover.source);
    TEST_ASSERT_FALSE(cover.too_large);
    TEST_ASSERT_EQUAL_INT(0, unlink("folder.png"));
}

static void test_report_lines(void)
{
    const image_t *jpeg = image_named("jpeg_420");
    put_string(&frames, 3, "TIT2", "Test Title");
    put_string(&frames, 3, "TPE1", "Test Artist");
    put_string(&frames, 3, "TALB", "Test Album");
    put_string(&frames, 3, "TRCK", "3/9");
    put_string(&frames, 3, "TYER", "2001");
    put_string(&frames, 3, "TCON", "Rock");
    put_apic(&frames, 3, 3, jpeg->data, jpeg->len);
    put_id3v2(&file, 3, 0, &frames);
    FILE *out = tmpfile();
    TEST_ASSERT_NOT_NULL(out);

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_tags_report(save("t.mp3", &file), out));

    char text[512] = {0};
    rewind(out);
    TEST_ASSERT_TRUE(fread(text, 1, sizeof(text) - 1, out) > 0);
    fclose(out);
    // The two times differ from run to run.
    for (char *ms = strstr(text, "ms="); ms != NULL; ms = strstr(ms + 4, "ms=")) {
        char *end = ms + 3;
        while (*end >= '0' && *end <= '9') {
            end++;
        }
        memmove(ms + 4, end, strlen(end) + 1);
        ms[3] = 'n';
    }
    char expected[512];
    snprintf(expected, sizeof(expected),
             "tags: title=Test Title artist=Test Artist album=Test Album track=3/9 "
             "year=2001 genre=Rock\ntags: ms=n\ncover: src=embedded 32x32 crc32=%08x\n"
             "cover: ms=n\n",
             (unsigned)jpeg->crc32);
    TEST_ASSERT_EQUAL_STRING(expected, text);
}

int main(void)
{
    enter_folder("aka_tags_cover");
    UNITY_BEGIN();
    RUN_TEST(test_thumbnails_match_the_reference);
    RUN_TEST(test_bars_are_black);
    RUN_TEST(test_folder_pictures_in_order);
    RUN_TEST(test_embedded_wins_and_a_broken_one_falls_back);
    RUN_TEST(test_report_lines);
    return UNITY_END();
}
