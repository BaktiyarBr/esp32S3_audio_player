// LRC files: E-1 (tags, offset, UTF-16, order, long lines) and E-7.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fake_lyrics.h"
#include "unity.h"

#define FIXTURE_BYTES 4096

static aka_lyrics_t lyrics;

void setUp(void)
{
    fake_lyrics_reset();
}

void tearDown(void)
{
    aka_lyrics_free(&lyrics);
}

// A file of tests/fixtures/lrc/.
static void parse_fixture(const char *name)
{
    static uint8_t data[FIXTURE_BYTES];
    const char *here = __FILE__;
    const char *tail = strstr(here, "components/aka_lyrics/");
    TEST_ASSERT_NOT_NULL(tail);
    char path[1024];
    snprintf(path, sizeof(path), "%.*stests/fixtures/lrc/%s", (int)(tail - here), here, name);
    FILE *file = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL_MESSAGE(file, path);
    const size_t len = fread(data, 1, sizeof(data), file);
    TEST_ASSERT_EQUAL_INT(0, fclose(file));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lyrics_parse_lrc(data, len, &lyrics));
}

static void parse(const char *text)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK,
                          aka_lyrics_parse_lrc((const uint8_t *)text, strlen(text), &lyrics));
}

static void assert_line(size_t index, uint32_t ms, const char *text)
{
    TEST_ASSERT_TRUE(index < lyrics.count);
    TEST_ASSERT_EQUAL_UINT32(ms, lyrics.lines[index].ms);
    TEST_ASSERT_EQUAL_STRING(text, lyrics.lines[index].text);
}

static void test_several_times_per_line_both_precisions_and_word_times(void)
{
    parse_fixture("multi.lrc");

    TEST_ASSERT_TRUE(lyrics.synced);
    TEST_ASSERT_EQUAL(AKA_LYRICS_LRC, lyrics.src);
    TEST_ASSERT_EQUAL_size_t(4, lyrics.count);
    assert_line(0, 12000, "Chorus line");
    assert_line(1, 20123, "Word by word");
    assert_line(2, 30000, "");
    assert_line(3, 42500, "Chorus line");
}

static void test_a_positive_offset_shows_lines_sooner_wherever_it_stands(void)
{
    parse_fixture("offset.lrc");

    assert_line(0, 0, "Early"); // 200 - 500 stops at 0
    assert_line(1, 9500, "Ten");
    assert_line(2, 19500, "Twenty");
}

static void test_a_negative_offset(void)
{
    parse("[offset:-1500]\n[00:01]a\n");

    assert_line(0, 2500, "a");
}

static void test_utf16_with_a_byte_order_mark(void)
{
    parse_fixture("utf16.lrc");

    TEST_ASSERT_EQUAL_size_t(2, lyrics.count);
    assert_line(0, 1000,
                "Gr\xc3\xbc\xc3\x9f"
                "e");
    assert_line(1, 2000, "\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82");
}

static void test_utf16_big_endian_and_utf8_with_a_mark(void)
{
    static const uint8_t big[] = {0xfe, 0xff, 0, '[', 0, '0', 0, ':',
                                  0,    '0',  0, '1', 0, ']', 0, 'x'};
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lyrics_parse_lrc(big, sizeof(big), &lyrics));
    assert_line(0, 1000, "x");
    aka_lyrics_free(&lyrics);

    parse("\xef\xbb\xbf[00:02.00]y\r\n");
    assert_line(0, 2000, "y");
}

static void test_out_of_order_times_are_sorted(void)
{
    parse_fixture("order.lrc");

    assert_line(0, 5000, "First");
    assert_line(1, 10000, "Second");
}

static void test_a_long_line_is_cut_at_200_characters(void)
{
    parse_fixture("long.lrc");

    TEST_ASSERT_EQUAL_size_t(2, lyrics.count);
    TEST_ASSERT_EQUAL_size_t(400, strlen(lyrics.lines[0].text)); // 2 bytes each
    assert_line(1, 2000, "short");
}

static void test_id_tags_are_left_out_and_other_brackets_stay(void)
{
    parse("[ar:A]\n[ti:T]\n[length: 03:00]\n[00:01.00][Chorus] sing\nnot timed\n");

    TEST_ASSERT_EQUAL_size_t(1, lyrics.count);
    assert_line(0, 1000, "[Chorus] sing");
}

static void test_a_file_without_times_is_unsynced(void)
{
    parse("[ti:T]\n\nfirst\n\n[Verse 2]\n\n\n");

    TEST_ASSERT_FALSE(lyrics.synced);
    TEST_ASSERT_EQUAL_size_t(3, lyrics.count);
    assert_line(0, 0, "first");
    assert_line(1, 0, "");
    assert_line(2, 0, "[Verse 2]");
}

static void test_nothing_to_show(void)
{
    parse("");
    TEST_ASSERT_EQUAL_size_t(0, lyrics.count);
    parse("[ar:A]\n[00:01.00]\n");
    TEST_ASSERT_EQUAL_size_t(0, lyrics.count);
    TEST_ASSERT_EQUAL(AKA_LYRICS_NONE, lyrics.src);
    TEST_ASSERT_EQUAL_STRING("none", aka_lyrics_src_name(lyrics.src));
}

static void test_damaged_input(void)
{
    parse("[00:\n[\n[99999999:00]x\n[00:01.00]<00:0 broken <tag> here\n[00:02.0000]z\n");

    TEST_ASSERT_EQUAL_size_t(1, lyrics.count);
    assert_line(0, 1000, "<00:0 broken <tag> here");
}

static void test_too_many_lines_are_dropped(void)
{
    static char text[(AKA_LYRICS_LINES_MAX + 10) * 16];
    size_t used = 0;
    for (int i = 0; i < AKA_LYRICS_LINES_MAX + 10; i++) {
        used += (size_t)snprintf(text + used, sizeof(text) - used, "[00:01]a\n");
    }
    parse(text);

    TEST_ASSERT_EQUAL_size_t(AKA_LYRICS_LINES_MAX, lyrics.count);
}

static void test_the_current_line(void)
{
    parse("[00:02]a\n[00:04]b\n");

    TEST_ASSERT_EQUAL_INT(-1, aka_lyrics_line_at(&lyrics, 1999));
    TEST_ASSERT_EQUAL_INT(0, aka_lyrics_line_at(&lyrics, 2000));
    TEST_ASSERT_EQUAL_INT(0, aka_lyrics_line_at(&lyrics, 3999));
    TEST_ASSERT_EQUAL_INT(1, aka_lyrics_line_at(&lyrics, 4000000));
}

static void test_no_memory(void)
{
    aka_test_psram_limit = 0; // the fallback to any memory still has it
    parse("[00:01]a\n");
    TEST_ASSERT_EQUAL_size_t(1, lyrics.count);
    aka_test_psram_limit = SIZE_MAX;
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_several_times_per_line_both_precisions_and_word_times);
    RUN_TEST(test_a_positive_offset_shows_lines_sooner_wherever_it_stands);
    RUN_TEST(test_a_negative_offset);
    RUN_TEST(test_utf16_with_a_byte_order_mark);
    RUN_TEST(test_utf16_big_endian_and_utf8_with_a_mark);
    RUN_TEST(test_out_of_order_times_are_sorted);
    RUN_TEST(test_a_long_line_is_cut_at_200_characters);
    RUN_TEST(test_id_tags_are_left_out_and_other_brackets_stay);
    RUN_TEST(test_a_file_without_times_is_unsynced);
    RUN_TEST(test_nothing_to_show);
    RUN_TEST(test_damaged_input);
    RUN_TEST(test_too_many_lines_are_dropped);
    RUN_TEST(test_the_current_line);
    RUN_TEST(test_no_memory);
    return UNITY_END();
}
