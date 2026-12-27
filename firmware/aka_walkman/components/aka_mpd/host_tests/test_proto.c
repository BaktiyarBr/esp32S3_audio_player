// The protocol's words: quoting, command lines, replies (ticket 044, FR-1, FR-4,
// E-5).
#include <string.h>

#include "aka_mpd_proto.h"
#include "unity.h"

#define ODD_ARTIST "Guns N' \"Roses\""

static char line[AKA_MPD_COMMAND_BYTES];

void setUp(void)
{
    line[0] = '\0';
}

void tearDown(void) {}

static bool command(const char *verb, const char *argument, const char *bare)
{
    const char *args[] = {argument};
    return aka_mpd_command(line, sizeof(line), verb, args, argument != NULL ? 1 : 0, bare);
}

static void test_quotes_in_a_name_are_escaped(void)
{
    TEST_ASSERT_TRUE(command("find artist", ODD_ARTIST, NULL));
    TEST_ASSERT_EQUAL_STRING("find artist \"Guns N' \\\"Roses\\\"\"\n", line);
}

static void test_backslash_and_unicode(void)
{
    TEST_ASSERT_TRUE(command("add", "a\\b/Björk 坂本.mp3", NULL));
    TEST_ASSERT_EQUAL_STRING("add \"a\\\\b/Björk 坂本.mp3\"\n", line);
}

static void test_words_after_the_arguments(void)
{
    TEST_ASSERT_TRUE(command("search any", "love", "window 0:51"));
    TEST_ASSERT_EQUAL_STRING("search any \"love\" window 0:51\n", line);
    TEST_ASSERT_TRUE(command("status", NULL, NULL));
    TEST_ASSERT_EQUAL_STRING("status\n", line);
}

// A name must not be able to add a command of its own.
static void test_a_line_break_is_refused(void)
{
    TEST_ASSERT_FALSE(command("add", "x\"\nclear", NULL));
    TEST_ASSERT_EQUAL_STRING("", line);
    TEST_ASSERT_FALSE(command("add", "x\ry", NULL));
}

static void test_a_line_that_does_not_fit(void)
{
    char small[10];
    const char *args[] = {"abcdefgh"};
    TEST_ASSERT_FALSE(aka_mpd_command(small, sizeof(small), "add", args, 1, NULL));
    TEST_ASSERT_EQUAL_STRING("", small);
}

static void test_reply_lines(void)
{
    const char *key = NULL;
    const char *value = NULL;
    char ok[] = "OK";
    TEST_ASSERT_EQUAL(AKA_MPD_LINE_OK, aka_mpd_line(ok, &key, &value));
    char pair[] = "Title: One: the start";
    TEST_ASSERT_EQUAL(AKA_MPD_LINE_PAIR, aka_mpd_line(pair, &key, &value));
    TEST_ASSERT_EQUAL_STRING("Title", key);
    TEST_ASSERT_EQUAL_STRING("One: the start", value);
    char ack[] = "ACK [50@0] {play} No such song";
    TEST_ASSERT_EQUAL(AKA_MPD_LINE_ACK, aka_mpd_line(ack, &key, &value));
    TEST_ASSERT_EQUAL_STRING("No such song", aka_mpd_ack_text(ack));
    char noise[] = "nonsense";
    TEST_ASSERT_EQUAL(AKA_MPD_LINE_OTHER, aka_mpd_line(noise, &key, &value));
}

static void test_greeting(void)
{
    char version[16];
    TEST_ASSERT_TRUE(aka_mpd_greeting("OK MPD 0.23.5", version, sizeof(version)));
    TEST_ASSERT_EQUAL_STRING("0.23.5", version);
    TEST_ASSERT_FALSE(aka_mpd_greeting("HTTP/1.1 200 OK", version, sizeof(version)));
}

static void test_server_addresses(void)
{
    char host[AKA_MPD_HOST_BYTES];
    uint16_t port = 0;
    TEST_ASSERT_TRUE(aka_mpd_address("music.local", host, &port));
    TEST_ASSERT_EQUAL_STRING("music.local", host);
    TEST_ASSERT_EQUAL(6600, port);
    TEST_ASSERT_TRUE(aka_mpd_address("server:6601", host, &port));
    TEST_ASSERT_EQUAL_STRING("server", host);
    TEST_ASSERT_EQUAL(6601, port);
    TEST_ASSERT_TRUE(aka_mpd_address("[fe80::1]:7000", host, &port));
    TEST_ASSERT_EQUAL_STRING("fe80::1", host);
    TEST_ASSERT_EQUAL(7000, port);
    TEST_ASSERT_TRUE(aka_mpd_address("fe80::1", host, &port));
    TEST_ASSERT_EQUAL(6600, port);
    TEST_ASSERT_FALSE(aka_mpd_address("", host, &port));
    TEST_ASSERT_FALSE(aka_mpd_address("server:0", host, &port));
    TEST_ASSERT_FALSE(aka_mpd_address("server:70000", host, &port));
    TEST_ASSERT_FALSE(aka_mpd_address("server:abc", host, &port));
    TEST_ASSERT_FALSE(aka_mpd_address("[fe80::1", host, &port));
    TEST_ASSERT_FALSE(aka_mpd_address(
        "a-name-that-is-much-too-long-for-the-buffer-that-holds-the-host-name.local", host,
        &port));
}

static void test_status_and_song(void)
{
    aka_mpd_status_t status = {.song_pos = -1, .volume = -1};
    aka_mpd_status_field(&status, "state", "play");
    aka_mpd_status_field(&status, "song", "3");
    aka_mpd_status_field(&status, "songid", "17");
    aka_mpd_status_field(&status, "elapsed", "12.345");
    aka_mpd_status_field(&status, "duration", "200");
    aka_mpd_status_field(&status, "volume", "85");
    aka_mpd_status_field(&status, "playlistlength", "9");
    aka_mpd_status_field(&status, "something", "else");
    TEST_ASSERT_EQUAL(AKA_MPD_PLAYING, status.state);
    TEST_ASSERT_EQUAL(3, status.song_pos);
    TEST_ASSERT_EQUAL(17, status.song_id);
    TEST_ASSERT_EQUAL(12345, status.elapsed_ms);
    TEST_ASSERT_EQUAL(200000, status.duration_ms);
    TEST_ASSERT_EQUAL(85, status.volume);
    TEST_ASSERT_EQUAL(9, status.queue_length);
    aka_mpd_status_field(&status, "state", "pause");
    TEST_ASSERT_EQUAL(AKA_MPD_PAUSED, status.state);
    aka_mpd_status_field(&status, "state", "stop");
    TEST_ASSERT_EQUAL(AKA_MPD_STOPPED, status.state);

    aka_mpd_song_t song = {0};
    aka_mpd_song_field(&song, "file", "a/b.flac");
    aka_mpd_song_field(&song, "Title", ODD_ARTIST);
    aka_mpd_song_field(&song, "Artist", "First");
    aka_mpd_song_field(&song, "Artist", "Second");
    aka_mpd_song_field(&song, "Album", "Record");
    aka_mpd_song_field(&song, "duration", "1.5");
    TEST_ASSERT_EQUAL_STRING("a/b.flac", song.file);
    TEST_ASSERT_EQUAL_STRING(ODD_ARTIST, song.title);
    TEST_ASSERT_EQUAL_STRING("First", song.artist);
    TEST_ASSERT_EQUAL_STRING("Record", song.album);
    TEST_ASSERT_EQUAL(1500, song.duration_ms);
}

static void test_bad_numbers(void)
{
    TEST_ASSERT_EQUAL(0, aka_mpd_seconds_ms("-3"));
    TEST_ASSERT_EQUAL(0, aka_mpd_seconds_ms("abc"));
    TEST_ASSERT_EQUAL(0, aka_mpd_seconds_ms("1e30"));
    TEST_ASSERT_EQUAL(0, aka_mpd_seconds_ms("nan"));
}

static void test_copy_keeps_characters_whole(void)
{
    char out[6];
    aka_mpd_copy(out, sizeof(out), "abcd\xc3\xb6"); // "abcdö" needs 7
    TEST_ASSERT_EQUAL_STRING("abcd", out);
    aka_mpd_copy(out, sizeof(out), "abc");
    TEST_ASSERT_EQUAL_STRING("abc", out);
    TEST_ASSERT_EQUAL_STRING("c.mp3", aka_mpd_basename("a/b/c.mp3"));
    TEST_ASSERT_EQUAL_STRING("c.mp3", aka_mpd_basename("c.mp3"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_quotes_in_a_name_are_escaped);
    RUN_TEST(test_backslash_and_unicode);
    RUN_TEST(test_words_after_the_arguments);
    RUN_TEST(test_a_line_break_is_refused);
    RUN_TEST(test_a_line_that_does_not_fit);
    RUN_TEST(test_reply_lines);
    RUN_TEST(test_greeting);
    RUN_TEST(test_server_addresses);
    RUN_TEST(test_status_and_song);
    RUN_TEST(test_bad_numbers);
    RUN_TEST(test_copy_keeps_characters_whole);
    return UNITY_END();
}
