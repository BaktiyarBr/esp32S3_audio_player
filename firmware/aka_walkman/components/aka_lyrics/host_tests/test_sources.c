// Where lyrics come from (E-5): embedded SYLT, then USLT, then the .lrc file.
// The tags are built in memory with aka_tags' fixture generator.
#include <string.h>
#include <unistd.h>

#include "fake_lyrics.h"
#include "tag_files.h"
#include "unity.h"

#define MS_FORMAT 2
#define LYRICS_TYPE 1
#define PICTURE_BYTES 20000

static blob_t frames;
static blob_t body;
static blob_t file;
static aka_lyrics_t lyrics;

void setUp(void)
{
    fake_lyrics_reset();
    frames.len = 0;
    body.len = 0;
    file.len = 0;
    (void)unlink("song.lrc");
}

void tearDown(void)
{
    aka_lyrics_free(&lyrics);
}

static void lrc_file(void)
{
    static const char text[] = "[00:01.00]from lrc\n";
    fake_lyrics_file("song.lrc", text, strlen(text));
}

static void load_bytes(const void *data, size_t len)
{
    fake_lyrics_file("song.mp3", data, len);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lyrics_load("song.mp3", &lyrics));
}

// The frames as a tag, with some audio after it.
static void load_tag(int version, uint8_t flags)
{
    put_id3v2(&file, version, flags, &frames);
    put(&file, "\xff\xfb audio", 8);
    load_bytes(file.data, file.len);
}

static void uslt(int version, const char *text)
{
    body.len = 0;
    put(&body, "\0eng\0", 5); // Latin-1, language, empty descriptor
    put(&body, text, strlen(text));
    put_frame(&frames, version, "USLT", 0, body.data, body.len, 0);
}

static void sylt_head(uint8_t encoding, uint8_t format)
{
    body.len = 0;
    put_be(&body, encoding, 1);
    put(&body, "eng", 3);
    put_be(&body, format, 1);
    put_be(&body, LYRICS_TYPE, 1);
    if (encoding == 1) {
        put(&body, "\xff\xfe\0\0", 4); // an empty descriptor with its mark
    } else {
        put_be(&body, 0, 1);
    }
}

static void sylt_entry(const char *text, uint32_t ms)
{
    put(&body, text, strlen(text) + 1);
    put_be(&body, ms, 4);
}

static void sylt_done(int version)
{
    put_frame(&frames, version, "SYLT", 0, body.data, body.len, 0);
}

static void simple_sylt(int version)
{
    sylt_head(0, MS_FORMAT);
    sylt_entry("synced two", 4000);
    sylt_entry("synced one", 2000);
    sylt_done(version);
}

static void assert_line(size_t index, uint32_t ms, const char *text)
{
    TEST_ASSERT_TRUE(index < lyrics.count);
    TEST_ASSERT_EQUAL_UINT32(ms, lyrics.lines[index].ms);
    TEST_ASSERT_EQUAL_STRING(text, lyrics.lines[index].text);
}

static void assert_row(size_t index, const char *text)
{
    TEST_ASSERT_TRUE(index < lyrics.row_count);
    TEST_ASSERT_EQUAL_size_t(strlen(text), lyrics.rows[index].bytes);
    TEST_ASSERT_EQUAL_MEMORY(text, lyrics.rows[index].text, strlen(text));
}

static void test_sylt_comes_before_uslt_and_lrc(void)
{
    lrc_file();
    uslt(3, "plain");
    simple_sylt(3);

    load_tag(3, 0);

    TEST_ASSERT_EQUAL(AKA_LYRICS_SYLT, lyrics.src);
    TEST_ASSERT_TRUE(lyrics.synced);
    TEST_ASSERT_EQUAL_size_t(2, lyrics.count);
    assert_line(0, 2000, "synced one");
    assert_line(1, 4000, "synced two");
}

static void test_uslt_comes_before_lrc(void)
{
    lrc_file();
    uslt(4, "\nfirst line\r\n\r\nsecond\n\n");

    load_tag(4, 0);

    TEST_ASSERT_EQUAL(AKA_LYRICS_USLT, lyrics.src);
    TEST_ASSERT_FALSE(lyrics.synced);
    TEST_ASSERT_EQUAL_size_t(3, lyrics.count);
    assert_line(0, 0, "first line");
    assert_line(1, 0, "");
    assert_line(2, 0, "second");
}

static void test_the_lrc_file_beside_it_without_embedded_lyrics(void)
{
    lrc_file();
    put_string(&frames, 3, "TIT2", "Title");

    load_tag(3, 0);

    TEST_ASSERT_EQUAL(AKA_LYRICS_LRC, lyrics.src);
    assert_line(0, 1000, "from lrc");
}

static void test_a_file_without_any(void)
{
    load_bytes("plain audio", 11);

    TEST_ASSERT_EQUAL(AKA_LYRICS_NONE, lyrics.src);
    TEST_ASSERT_EQUAL_size_t(0, lyrics.count);
}

static void test_a_file_that_is_not_there(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lyrics_load("none/at.all", &lyrics));
    TEST_ASSERT_EQUAL_size_t(0, lyrics.count);
}

static void test_unsynced_rows_break_between_words(void)
{
    uslt(3, "a line that is wider than the screen\nsupercalifragilisticexpialidocious");

    load_tag(3, 0);

    TEST_ASSERT_EQUAL_size_t(6, lyrics.row_count);
    assert_row(0, "a line that is");
    assert_row(1, "wider than the");
    assert_row(2, "screen");
    assert_row(3, "supercalifragi");
    assert_row(4, "listicexpialid");
    assert_row(5, "ocious");
}

static void test_syllables_are_joined_up_to_the_next_line_break(void)
{
    sylt_head(0, MS_FORMAT);
    sylt_entry("Stran", 1000);
    sylt_entry("gers ", 1100);
    sylt_entry("here", 1200);
    sylt_entry("\nnext", 3000);
    sylt_entry(" one", 3100);
    sylt_done(3);

    load_tag(3, 0);

    TEST_ASSERT_EQUAL_size_t(2, lyrics.count);
    assert_line(0, 1000, "Strangers here");
    assert_line(1, 3000, "next one");
}

static void test_utf16_sylt(void)
{
    sylt_head(1, MS_FORMAT);
    put(&body, "\xff\xfe\xfc\0\0\0", 6); // "ü"
    put_be(&body, 500, 4);
    put(&body, "a\0\0\0", 4); // no mark: the order of the one before
    put_be(&body, 900, 4);
    sylt_done(4);

    load_tag(4, 0);

    TEST_ASSERT_EQUAL_size_t(2, lyrics.count);
    assert_line(0, 500, "\xc3\xbc");
    assert_line(1, 900, "a");
}

static void test_sylt_in_mpeg_frames_is_passed_over(void)
{
    sylt_head(0, 1);
    sylt_entry("frames", 10);
    sylt_done(3);
    uslt(3, "plain");

    load_tag(3, 0);

    TEST_ASSERT_EQUAL(AKA_LYRICS_USLT, lyrics.src);
}

static void test_lyrics_behind_a_picture(void)
{
    static uint8_t picture[PICTURE_BYTES];
    put_apic(&frames, 3, 3, picture, sizeof(picture));
    simple_sylt(3);

    load_tag(3, 0);

    TEST_ASSERT_EQUAL(AKA_LYRICS_SYLT, lyrics.src);
}

// Unsynchronisation puts a 0 after every 0xFF.
static size_t unsynchronise(const uint8_t *from, size_t len, uint8_t *to)
{
    size_t used = 0;
    for (size_t i = 0; i < len; i++) {
        to[used++] = from[i];
        if (from[i] == 0xff) {
            to[used++] = 0;
        }
    }
    return used;
}

static void test_an_unsynchronised_2_3_tag(void)
{
    static blob_t unsynced;
    uslt(3, "\xff umlaut");
    put_string(&frames, 3, "TIT2", "Title");
    unsynced.len = unsynchronise(frames.data, frames.len, unsynced.data);
    put_id3v2(&file, 3, 0x80, &unsynced);

    load_bytes(file.data, file.len);

    assert_line(0, 0, "\xc3\xbf umlaut");
}

static void test_an_unsynchronised_2_4_frame(void)
{
    static uint8_t unsynced[64];
    static const uint8_t plain[] = {0, 'e', 'n', 'g', 0, 0xff, 'x'};
    const size_t len = unsynchronise(plain, sizeof(plain), unsynced);
    put_frame(&frames, 4, "USLT", 0x02, unsynced, len, 0);

    load_tag(4, 0);

    assert_line(0, 0, "\xc3\xbfx");
}

static void test_an_extended_header_and_a_compressed_frame(void)
{
    static blob_t with_header;
    put_be(&with_header, 6, 4); // 2.3: six bytes follow
    put(&with_header, "\0\0\0\0\0\0", 6);
    put_frame(&frames, 3, "USLT", 0x80, "compressed", 10, 0);
    uslt(3, "after it");
    put(&with_header, frames.data, frames.len);
    put_id3v2(&file, 3, 0x40, &with_header);

    load_bytes(file.data, file.len);

    TEST_ASSERT_EQUAL_size_t(1, lyrics.count);
    assert_line(0, 0, "after it");
}

static void test_a_frame_longer_than_the_tag_is_not_trusted(void)
{
    lrc_file();
    put_frame(&frames, 3, "USLT", 0, "\0eng\0x", 6, 0x7fffffff);

    load_tag(3, 0);

    TEST_ASSERT_EQUAL(AKA_LYRICS_LRC, lyrics.src);
}

static void test_a_tag_longer_than_the_file(void)
{
    simple_sylt(3);
    put_id3v2(&file, 3, 0, &frames);

    load_bytes(file.data, file.len - 9); // cut in the last entry

    TEST_ASSERT_EQUAL(AKA_LYRICS_NONE, lyrics.src);
}

static void test_damaged_bodies(void)
{
    put_frame(&frames, 3, "SYLT", 0, "\0eng\2\1\0unterminated", 19, 0);
    put_frame(&frames, 3, "SYLT", 0, "\0eng\2", 5, 0);
    put_frame(&frames, 3, "SYLT", 0,
              "\x09"
              "eng\2\1\0a\0\0\0\0\1",
              13, 0);
    put_frame(&frames, 3, "USLT", 0, "\1eng", 4, 0);
    put_frame(&frames, 3, "USLT", 0, "", 0, 0);

    load_tag(3, 0);

    TEST_ASSERT_EQUAL(AKA_LYRICS_NONE, lyrics.src);
}

static void test_a_huge_lrc_file_is_read_in_part(void)
{
    static char text[AKA_LYRICS_FILE_BYTES_MAX + 4096];
    memset(text, 'x', sizeof(text));
    static const char first[] = "[00:01.00]start\n";
    memcpy(text, first, strlen(first));
    fake_lyrics_file("song.lrc", text, sizeof(text));

    load_bytes("audio", 5);

    TEST_ASSERT_EQUAL_size_t(1, lyrics.count);
    assert_line(0, 1000, "start");
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_sylt_comes_before_uslt_and_lrc);
    RUN_TEST(test_uslt_comes_before_lrc);
    RUN_TEST(test_the_lrc_file_beside_it_without_embedded_lyrics);
    RUN_TEST(test_a_file_without_any);
    RUN_TEST(test_a_file_that_is_not_there);
    RUN_TEST(test_unsynced_rows_break_between_words);
    RUN_TEST(test_syllables_are_joined_up_to_the_next_line_break);
    RUN_TEST(test_utf16_sylt);
    RUN_TEST(test_sylt_in_mpeg_frames_is_passed_over);
    RUN_TEST(test_lyrics_behind_a_picture);
    RUN_TEST(test_an_unsynchronised_2_3_tag);
    RUN_TEST(test_an_unsynchronised_2_4_frame);
    RUN_TEST(test_an_extended_header_and_a_compressed_frame);
    RUN_TEST(test_a_frame_longer_than_the_tag_is_not_trusted);
    RUN_TEST(test_a_tag_longer_than_the_file);
    RUN_TEST(test_damaged_bodies);
    RUN_TEST(test_a_huge_lrc_file_is_read_in_part);
    return UNITY_END();
}
