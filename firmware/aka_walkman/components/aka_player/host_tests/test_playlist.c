// M3U, PLS and CUE files, those of the SD fixture pack first.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "fake_player.h"
#include "host_log.h"
#include "playlist_pack.h"
#include "unity.h"

#define ENTRIES_MAX 8
#define UNICODE_NAME "名前_ünï_ñ.flac"

static aka_queue_entry_t got[ENTRIES_MAX];
static size_t got_count;
static aka_player_playlist_result_t result;

static esp_err_t collect(const aka_queue_entry_t *entry)
{
    TEST_ASSERT_TRUE(got_count < ENTRIES_MAX);
    got[got_count++] = *entry;
    return ESP_OK;
}

static esp_err_t load(const char *path)
{
    got_count = 0;
    return aka_player_playlist_load(path, collect, &result);
}

static const char *write_text(const char *name, const char *text)
{
    static char path[64];
    snprintf(path, sizeof(path), "%s", name);
    FILE *file = fopen(path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    fputs(text, file);
    fclose(file);
    return path;
}

// For names longer than write_text() keeps.
static void write_text_at(const char *path, const char *text)
{
    FILE *file = fopen(path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    fputs(text, file);
    fclose(file);
}

static void assert_entry(size_t i, const char *path, uint32_t start_ms, uint32_t end_ms,
                         unsigned track)
{
    TEST_ASSERT_EQUAL_STRING(path, got[i].path);
    TEST_ASSERT_EQUAL_UINT32(start_ms, got[i].start_ms);
    TEST_ASSERT_EQUAL_UINT32(end_ms, got[i].end_ms);
    TEST_ASSERT_EQUAL_UINT32(track, got[i].cue_track);
}

void setUp(void)
{
    aka_host_log_reset();
}

void tearDown(void) {}

static void test_pack_m3u8(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, load(PLAYLIST_PACK "/test/list.m3u8"));
    TEST_ASSERT_EQUAL_UINT32(3, result.added);
    TEST_ASSERT_EQUAL_UINT32(0, result.missing);
    assert_entry(0, PLAYLIST_PACK "/test/flac_44100_16.flac", 0, 0, 0);
    assert_entry(1, PLAYLIST_PACK "/test/mp3_44100.mp3", 0, 0, 0);
    assert_entry(2, PLAYLIST_PACK "/test/" UNICODE_NAME, 0, 0, 0);
}

static void test_pack_pls(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, load(PLAYLIST_PACK "/test/list.pls"));
    TEST_ASSERT_EQUAL_UINT32(3, got_count);
    assert_entry(0, PLAYLIST_PACK "/test/wav_44100_16.wav", 0, 0, 0);
    assert_entry(1, PLAYLIST_PACK "/test/flac_44100_16.flac", 0, 0, 0);
    assert_entry(2, PLAYLIST_PACK "/test/mp3_44100.mp3", 0, 0, 0);
}

static void test_pack_cue(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, load(PLAYLIST_PACK "/test/album.cue"));
    TEST_ASSERT_EQUAL_UINT32(3, got_count);
    assert_entry(0, PLAYLIST_PACK "/test/album.flac", 0, 10000, 1);
    assert_entry(1, PLAYLIST_PACK "/test/album.flac", 10000, 20000, 2);
    assert_entry(2, PLAYLIST_PACK "/test/album.flac", 20000, 0, 3);
}

static void test_cue_with_two_files_and_frames(void)
{
    write_text("one.wav", "");
    write_text("two.wav", "");
    const char *cue = write_text("two.cue", "\xEF\xBB\xBF"
                                            "FILE \"one.wav\" WAVE\r\n"
                                            "  TRACK 01 AUDIO\r\n    INDEX 01 00:00:00\r\n"
                                            "  TRACK 02 AUDIO\r\n    INDEX 00 00:59:00\r\n"
                                            "    INDEX 01 01:02:37\r\n"
                                            "file two.wav wave\r\n"
                                            "  TRACK 03 AUDIO\r\n    INDEX 01 00:00:01\r\n");
    TEST_ASSERT_EQUAL_INT(ESP_OK, load(cue));
    TEST_ASSERT_EQUAL_UINT32(3, got_count);
    assert_entry(0, "one.wav", 0, 62493, 1); // 37 frames are 493 ms
    assert_entry(1, "one.wav", 62493, 0, 2);
    assert_entry(2, "two.wav", 13, 0, 3);
}

static void test_missing_entries_are_logged_and_skipped(void)
{
    write_text("here.wav", "");
    const char *list = write_text("some.m3u", "#EXTM3U\n\ngone.wav\n#EXTINF:1,x\nhere.wav\n"
                                              "http://example.com/radio.mp3\n");
    TEST_ASSERT_EQUAL_INT(ESP_OK, load(list));
    TEST_ASSERT_EQUAL_UINT32(1, result.added);
    TEST_ASSERT_EQUAL_UINT32(2, result.missing);
    assert_entry(0, "here.wav", 0, 0, 0);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "play: missing file=gone.wav\n"));
}

static void test_relative_paths_with_folders_and_backslashes(void)
{
    mkdir("lists", 0700);
    mkdir("music", 0700);
    write_text("music/a.wav", "");
    const char *list = write_text("lists/l.m3u8", "..\\music\\a.wav\r\n./../music/a.wav\n");
    TEST_ASSERT_EQUAL_INT(ESP_OK, load(list));
    TEST_ASSERT_EQUAL_UINT32(2, got_count);
    assert_entry(0, "music/a.wav", 0, 0, 0);
    assert_entry(1, "music/a.wav", 0, 0, 0);
}

// "<250 x d>/<250 x e>/<name>": `length` bytes in all.
static void long_file(char *path, size_t length)
{
    char folder[251];
    memset(folder, 'd', 250);
    folder[250] = '\0';
    mkdir(folder, 0700);
    memset(path, 0, length + 1);
    memcpy(path, folder, 250);
    path[250] = '/';
    memset(path + 251, 'e', 250);
    mkdir(path, 0700);
    path[501] = '/';
    memset(path + 502, 'f', length - 502);
    write_text_at(path, "");
}

static void test_a_line_with_a_path_of_511_bytes(void)
{
    char file[512];
    char line[520];
    long_file(file, 511);
    snprintf(line, sizeof(line), "%s\r\n", file);
    TEST_ASSERT_EQUAL_INT(ESP_OK, load(write_text("long.m3u8", "\xEF\xBB\xBF")));
    FILE *list = fopen("long.m3u8", "ab");
    TEST_ASSERT_NOT_NULL(list);
    fputs(line, list);
    fclose(list);
    TEST_ASSERT_EQUAL_INT(ESP_OK, load("long.m3u8"));
    TEST_ASSERT_EQUAL_UINT32(1, result.added);
    TEST_ASSERT_EQUAL_UINT32(0, result.missing);
    assert_entry(0, file, 0, 0, 0);
}

static void test_a_path_of_512_bytes_is_refused(void)
{
    char file[513];
    char line[520];
    long_file(file, 512);
    snprintf(line, sizeof(line), "%s\n", file);
    TEST_ASSERT_EQUAL_INT(ESP_OK, load(write_text("over.m3u8", line)));
    TEST_ASSERT_EQUAL_UINT32(0, result.added);
    TEST_ASSERT_EQUAL_UINT32(1, result.missing);
}

static void test_bad_playlists(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, load("no_such.m3u"));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, load("song.wav"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_pack_m3u8);
    RUN_TEST(test_pack_pls);
    RUN_TEST(test_pack_cue);
    RUN_TEST(test_cue_with_two_files_and_frames);
    RUN_TEST(test_missing_entries_are_logged_and_skipped);
    RUN_TEST(test_relative_paths_with_folders_and_backslashes);
    RUN_TEST(test_a_line_with_a_path_of_511_bytes);
    RUN_TEST(test_a_path_of_512_bytes_is_refused);
    RUN_TEST(test_bad_playlists);
    return UNITY_END();
}
