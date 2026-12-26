// Favourites and playlists on the card, through their console commands.
#include <stdio.h>
#include <string.h>

#include "aka_console_priv.h"
#include "browse_port.h"
#include "browse_store.h"
#include "host_port.h"
#include "unity.h"

#define LINE_BYTES 700

void setUp(void)
{
    test_card_new();
    test_file("test.flac", "x");
    test_file("test/flac_44100_16.flac", "x");
    test_file("Music/two words.mp3", "x");
}

void tearDown(void)
{
    test_card_remove();
}

static void run(const char *format, const char *path)
{
    char line[LINE_BYTES];
    snprintf(line, sizeof(line), format, path);
    aka_console_execute(line);
}

static void test_fav_add_writes_the_path_once(void)
{
    run("fav add \"%s\"", test_path("test.flac"));
    run("fav add \"%s\"", test_path("test.flac"));
    run("fav add \"%s\"", test_path("Music/two words.mp3"));

    char expected[LINE_BYTES * 2];
    snprintf(expected, sizeof(expected), "%s\n%s\n", test_path("test.flac"),
             test_path("Music/two words.mp3"));
    TEST_ASSERT_EQUAL_STRING(expected, test_content(".aka/fav.txt"));
    TEST_ASSERT_TRUE(aka_browse_fav_has(test_path("test.flac")));
}

static void test_fav_remove_takes_only_that_line(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_fav_add(test_path("test.flac")));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_fav_add(test_path("Music/two words.mp3")));

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_fav_remove(test_path("test.flac")));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_browse_fav_remove(test_path("test.flac")));

    char expected[LINE_BYTES];
    snprintf(expected, sizeof(expected), "%s\n", test_path("Music/two words.mp3"));
    TEST_ASSERT_EQUAL_STRING(expected, test_content(".aka/fav.txt"));
}

static void test_fav_add_refuses_what_is_no_file_on_the_card(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_browse_fav_add(test_path("none.flac")));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_browse_fav_add(test_path("Music")));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, aka_browse_fav_add("/etc/hostname"));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, aka_browse_fav_add(test_path("test/../x")));
    TEST_ASSERT_EQUAL_STRING("", test_content(".aka/fav.txt"));
}

static void test_fav_recovers_a_file_whose_rename_was_cut(void)
{
    test_file(".aka/fav.txt.tmp", "/sdcard/kept.flac\n");
    TEST_ASSERT_TRUE(aka_browse_fav_has("/sdcard/kept.flac"));
}

// The steps of eval E-8.
static void test_playlist_editing(void)
{
    run("pl create %s", "ticket24");
    run("pl add ticket24 %s", test_path("test.flac"));
    run("pl add ticket24 %s", test_path("test/flac_44100_16.flac"));
    TEST_ASSERT_EQUAL_STRING("../test.flac\n../test/flac_44100_16.flac\n",
                             test_content("Playlists/ticket24.m3u8"));

    run("pl remove ticket24 %s", "0");
    TEST_ASSERT_EQUAL_STRING("../test/flac_44100_16.flac\n",
                             test_content("Playlists/ticket24.m3u8"));

    run("pl rename ticket24 %s", "t24b");
    aka_browse_names_t names;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_list(&names));
    TEST_ASSERT_EQUAL_size_t(1, names.count);
    TEST_ASSERT_EQUAL_STRING("t24b", names.names[0]);
    aka_browse_names_free(&names);

    run("pl delete %s", "t24b");
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_list(&names));
    TEST_ASSERT_EQUAL_size_t(0, names.count);
    aka_browse_names_free(&names);
}

static void test_playlist_names(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_create("b"));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_create("A"));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE, aka_browse_pl_create("b"));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE, aka_browse_pl_rename("A", "b"));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_browse_pl_rename("c", "d"));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_browse_pl_delete("c"));
    static const char *const bad[] = {"", "a/b", "../x", ".hidden", "a:b", "end.", "end "};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(ESP_ERR_INVALID_ARG, aka_browse_pl_create(bad[i]), bad[i]);
    }
    aka_browse_names_t names;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_list(&names));
    TEST_ASSERT_EQUAL_size_t(2, names.count);
    TEST_ASSERT_EQUAL_STRING("A", names.names[0]);
    TEST_ASSERT_EQUAL_STRING("b", names.names[1]);
    aka_browse_names_free(&names);
}

static void test_default_name_is_the_first_free_one(void)
{
    char name[AKA_BROWSE_NAME_BYTES];
    aka_browse_pl_default_name(name, sizeof(name));
    TEST_ASSERT_EQUAL_STRING("Playlist 1", name);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_create(name));
    aka_browse_pl_default_name(name, sizeof(name));
    TEST_ASSERT_EQUAL_STRING("Playlist 2", name);
}

static char seen[LINE_BYTES * 8];

static void collect(void *ctx, const char *path)
{
    (void)ctx;
    strcat(seen, path + strlen(aka_browse_port_root()));
    strcat(seen, ";");
}

static void test_entries_resolve_as_written_on_a_computer(void)
{
    test_file("Playlists/pc.m3u8", "\xEF\xBB\xBF#EXTM3U\r\n#EXTINF:1,x\r\n"
                                   "..\\Music\\two words.mp3\r\n\r\n/test.flac\r\nsub/a.mp3\r\n"
                                   "#hash\r\n");
    seen[0] = '\0';
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_each("pc", collect, NULL));
    TEST_ASSERT_EQUAL_STRING("/Music/two words.mp3;/test.flac;/Playlists/sub/a.mp3;", seen);
}

static void test_remove_takes_the_extinf_line_with_the_entry(void)
{
    test_file("Playlists/pc.m3u8", "#EXTM3U\n#EXTINF:1,a\na.mp3\n#EXTINF:2,b\nb.mp3");
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_remove("pc", 0));
    TEST_ASSERT_EQUAL_STRING("#EXTM3U\n#EXTINF:2,b\nb.mp3\n",
                             test_content("Playlists/pc.m3u8"));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_browse_pl_remove("pc", 1));
}

static void test_entries_in_the_playlist_folder_stay_relative(void)
{
    test_file("Playlists/#1.mp3", "x");
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_create("p"));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_add("p", test_path("Playlists/#1.mp3")));
    TEST_ASSERT_EQUAL_STRING("./#1.mp3\n", test_content("Playlists/p.m3u8"));
    seen[0] = '\0';
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_each("p", collect, NULL));
    TEST_ASSERT_EQUAL_STRING("/Playlists/#1.mp3;", seen);
}

static void test_a_playlist_whose_rename_was_cut_is_kept(void)
{
    test_file("Playlists/cut.m3u8.tmp", "a.mp3\n");
    aka_browse_names_t names;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_list(&names));
    TEST_ASSERT_EQUAL_size_t(1, names.count);
    TEST_ASSERT_EQUAL_STRING("cut", names.names[0]);
    aka_browse_names_free(&names);

    seen[0] = '\0';
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_each("cut", collect, NULL));
    TEST_ASSERT_EQUAL_STRING("/Playlists/a.mp3;", seen);
    TEST_ASSERT_EQUAL_STRING("a.mp3\n", test_content("Playlists/cut.m3u8"));
}

static void test_a_deleted_playlist_stays_deleted(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_create("p"));
    test_file("Playlists/p.m3u8.tmp", "half"); // a write that was cut
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_delete("p"));

    aka_browse_names_t names;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_list(&names));
    TEST_ASSERT_EQUAL_size_t(0, names.count);
    aka_browse_names_free(&names);
}

static void test_add_needs_the_playlist_and_the_file(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_browse_pl_add("none", test_path("test.flac")));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_pl_create("p"));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_browse_pl_add("p", test_path("none.mp3")));
    TEST_ASSERT_EQUAL_STRING("", test_content("Playlists/p.m3u8"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_fav_add_writes_the_path_once);
    RUN_TEST(test_fav_remove_takes_only_that_line);
    RUN_TEST(test_fav_add_refuses_what_is_no_file_on_the_card);
    RUN_TEST(test_fav_recovers_a_file_whose_rename_was_cut);
    RUN_TEST(test_playlist_editing);
    RUN_TEST(test_playlist_names);
    RUN_TEST(test_default_name_is_the_first_free_one);
    RUN_TEST(test_entries_resolve_as_written_on_a_computer);
    RUN_TEST(test_remove_takes_the_extinf_line_with_the_entry);
    RUN_TEST(test_entries_in_the_playlist_folder_stay_relative);
    RUN_TEST(test_a_playlist_whose_rename_was_cut_is_kept);
    RUN_TEST(test_a_deleted_playlist_stays_deleted);
    RUN_TEST(test_add_needs_the_playlist_and_the_file);
    return UNITY_END();
}
