// Text encodings of the tags, converted to UTF-8 and cut at 127 bytes.
#include <string.h>

#include "aka_tags.h"
#include "tag_files.h"
#include "unity.h"

static blob_t frames;
static blob_t file;
static aka_tags_t tags;

void setUp(void)
{
    frames.len = 0;
    file.len = 0;
}

void tearDown(void) {}

static void read_tag(int version)
{
    put_id3v2(&file, version, 0, &frames);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_tags_read(save("t.mp3", &file), &tags));
    TEST_ASSERT_FALSE(tags.corrupt);
}

static void test_id3v23_utf16_with_bom(void)
{
    // "Né 😀" little endian, "Å" big endian, both with their BOM.
    const uint8_t little[] = {0xff, 0xfe, 'N', 0, 0xe9, 0, ' ', 0, 0x3d, 0xd8, 0x00, 0xde, 0, 0};
    const uint8_t big[] = {0xfe, 0xff, 0x00, 0xc5};
    put_text(&frames, 3, "TIT2", 1, little, sizeof(little));
    put_text(&frames, 3, "TPE1", 1, big, sizeof(big));

    read_tag(3);

    TEST_ASSERT_EQUAL_STRING("N\xc3\xa9 \xf0\x9f\x98\x80", tags.title);
    TEST_ASSERT_EQUAL_STRING("\xc3\x85", tags.artist);
}

static void test_utf16_without_bom(void)
{
    const uint8_t little[] = {'A', 0, 'b', 0};
    const uint8_t big[] = {0, 'C', 0, 'd'};
    put_text(&frames, 3, "TIT2", 1, little, sizeof(little));
    put_text(&frames, 3, "TPE1", 1, big, sizeof(big));
    put_text(&frames, 3, "TALB", 2, big, sizeof(big));

    read_tag(3);

    TEST_ASSERT_EQUAL_STRING("Ab", tags.title);
    TEST_ASSERT_EQUAL_STRING("Cd", tags.artist);
    TEST_ASSERT_EQUAL_STRING("Cd", tags.album);
}

static void test_id3v24_utf8(void)
{
    const char *title = "Caf\xc3\xa9 \xe5\x90\x8d";
    put_text(&frames, 4, "TIT2", 3, title, strlen(title));

    read_tag(4);

    TEST_ASSERT_EQUAL_STRING(title, tags.title);
}

static void test_latin1(void)
{
    put_string(&frames, 3, "TIT2", "Caf\xe9  ");

    read_tag(3);

    TEST_ASSERT_EQUAL_STRING("Caf\xc3\xa9", tags.title);
}

static void test_bad_utf8_and_line_breaks_are_replaced(void)
{
    const char *title = "a\xff\nb";
    put_text(&frames, 4, "TIT2", 3, title, strlen(title));

    read_tag(4);

    TEST_ASSERT_EQUAL_STRING("a\xef\xbf\xbd b", tags.title);
}

static void test_200_byte_title_is_cut_at_127(void)
{
    char title[200];
    memset(title, 'x', sizeof(title));
    put_text(&frames, 4, "TIT2", 3, title, sizeof(title));

    read_tag(4);

    TEST_ASSERT_EQUAL_size_t(127, strlen(tags.title));
}

static void test_cut_keeps_whole_characters(void)
{
    // 100 "é" are 200 bytes of UTF-8; 63 fit, as a half one must not.
    char title[100];
    memset(title, 0xe9, sizeof(title));
    put_text(&frames, 3, "TIT2", 0, title, sizeof(title));
    // Nothing may slip in behind the character that did not fit.
    char mixed[130];
    memset(mixed, 'x', 126);
    memcpy(mixed + 126, "\xe9y", 2);
    put_text(&frames, 3, "TPE1", 0, mixed, 128);

    read_tag(3);

    TEST_ASSERT_EQUAL_size_t(126, strlen(tags.title));
    TEST_ASSERT_EQUAL_STRING("\xc3\xa9", tags.title + 124);
    TEST_ASSERT_EQUAL_size_t(126, strlen(tags.artist));
    TEST_ASSERT_EQUAL_CHAR('x', tags.artist[125]);
}

int main(void)
{
    enter_folder("aka_tags_text");
    UNITY_BEGIN();
    RUN_TEST(test_id3v23_utf16_with_bom);
    RUN_TEST(test_utf16_without_bom);
    RUN_TEST(test_id3v24_utf8);
    RUN_TEST(test_latin1);
    RUN_TEST(test_bad_utf8_and_line_breaks_are_replaced);
    RUN_TEST(test_200_byte_title_is_cut_at_127);
    RUN_TEST(test_cut_keeps_whole_characters);
    return UNITY_END();
}
