// Scanning a folder of real files: tags, rescan, aborting and the index file.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#include "aka_lib_priv.h"
#include "host_log.h"
#include "tag_files.h"
#include "unity.h"

#define ROOT "card"
#define INDEX ROOT "/.aka/library.idx"
#define TEMP ROOT "/.aka/library.tmp"
#define OLD_TIME 1000000000

typedef struct {
    int cancel_after; // entries, -1 never
    int pauses;
    bool alive;
} card_t;

static card_t card;
static aka_lib_index_t *loaded;
static aka_library_item_t items[AKA_LIBRARY_PAGE];
static aka_library_result_t result;
static blob_t frames;
static blob_t file;

static bool cancelled(void *ctx)
{
    const card_t *state = ctx;
    return state->cancel_after >= 0 && state->pauses >= state->cancel_after;
}

static bool card_alive(void *ctx)
{
    return ((const card_t *)ctx)->alive;
}

static void pause_hook(void *ctx)
{
    ((card_t *)ctx)->pauses++;
}

static const aka_lib_scan_hooks_t hooks = {
    .cancelled = cancelled, .card_alive = card_alive, .pause = pause_hook, .ctx = &card};

static void make_folder(const char *path)
{
    TEST_ASSERT_EQUAL_INT(0, mkdir(path, 0755));
}

static void write_track(const char *path, const char *title, const char *artist,
                        const char *album, const char *track)
{
    frames.len = 0;
    file.len = 0;
    put_string(&frames, 3, "TIT2", title);
    put_string(&frames, 3, "TPE1", artist);
    put_string(&frames, 3, "TALB", album);
    put_string(&frames, 3, "TRCK", track);
    put_id3v2(&file, 3, 0, &frames);
    save(path, &file);
    const struct utimbuf times = {.actime = OLD_TIME, .modtime = OLD_TIME};
    TEST_ASSERT_EQUAL_INT(0, utime(path, &times));
}

static void write_bytes(const char *path, const char *text)
{
    FILE *out = fopen(path, "wb");
    TEST_ASSERT_NOT_NULL(out);
    fputs(text, out);
    fclose(out);
}

void setUp(void)
{
    TEST_ASSERT_EQUAL_INT(0, system("rm -rf " ROOT));
    make_folder(ROOT);
    make_folder(ROOT "/Music");
    make_folder(ROOT "/Music/a");
    write_track(ROOT "/Music/a/one.mp3", "One", "Artist", "Album", "1");
    write_track(ROOT "/Music/a/two.mp3", "Two", "Artist", "Album", "2");
    write_track(ROOT "/top.mp3", "Top", "Other", "Else", "1");
    card = (card_t){.cancel_after = -1, .alive = true};
    loaded = NULL;
    aka_host_log_reset();
}

void tearDown(void)
{
    aka_lib_index_free(loaded);
}

// A rescan on top of what is loaded, which it replaces when it succeeds.
static esp_err_t scan(void)
{
    aka_lib_index_t *next = NULL;
    card.pauses = 0;
    aka_host_log_reset();
    const esp_err_t err = aka_lib_scan(ROOT, loaded, &hooks, &next);
    if (err == ESP_OK) {
        aka_lib_index_free(loaded);
        loaded = next;
    } else {
        TEST_ASSERT_NULL(next);
    }
    return err;
}

static void assert_log(const char *text)
{
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(aka_host_log_text(), text), aka_host_log_text());
}

static void search(const char *text)
{
    const aka_library_query_t query = {.kind = AKA_LIBRARY_SEARCH, .text = text};
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lib_run_query(loaded, ROOT, &query, items,
                                                    AKA_LIBRARY_PAGE, &result));
}

static void test_first_scan_reads_tags_and_writes_the_index(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, scan());
    assert_log("scan done tracks=3 albums=2 artists=2 scan_ms=");
    assert_log("scan read=3 unchanged=0 removed=0 failed=0");
    search("two");
    TEST_ASSERT_EQUAL_size_t(1, result.total);
    TEST_ASSERT_EQUAL_STRING("Artist", items[0].artist);
    TEST_ASSERT_EQUAL_UINT16(2, items[0].track);
    TEST_ASSERT_EQUAL_STRING(ROOT "/Music/a/two.mp3", items[0].path);
    TEST_ASSERT_EQUAL_INT(-1, access(TEMP, F_OK));

    aka_lib_index_t *from_file = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lib_index_read(INDEX, &from_file));
    TEST_ASSERT_EQUAL_UINT32(3, from_file->header->track_count);
    aka_lib_index_free(from_file);
}

static void test_a_file_without_tags_gets_its_name_and_unknown(void)
{
    write_bytes(ROOT "/x.mp3", "no tags here");
    TEST_ASSERT_EQUAL_INT(ESP_OK, scan());
    search("unknown");
    TEST_ASSERT_EQUAL_size_t(1, result.total);
    TEST_ASSERT_EQUAL_STRING("x", items[0].name);
    TEST_ASSERT_EQUAL_STRING("Unknown", items[0].artist);
    TEST_ASSERT_EQUAL_STRING("Unknown", items[0].album);
}

static void test_other_and_hidden_files_are_left_out(void)
{
    write_bytes(ROOT "/cover.jpg", "x");
    write_bytes(ROOT "/noextension", "x");
    write_bytes(ROOT "/._top.mp3", "x");
    make_folder(ROOT "/.trash");
    write_bytes(ROOT "/.trash/gone.mp3", "x");
    make_folder(ROOT "/$RECYCLE.BIN");
    write_bytes(ROOT "/$RECYCLE.BIN/gone.mp3", "x");
    write_bytes(ROOT "/loud.FLAC", "not really");
    TEST_ASSERT_EQUAL_INT(ESP_OK, scan());
    assert_log("scan done tracks=4 ");
}

static void test_names_with_a_dollar_are_music_too(void)
{
    make_folder(ROOT "/$uicideboy$");
    write_bytes(ROOT "/$uicideboy$/$ave Me.mp3", "x");
    TEST_ASSERT_EQUAL_INT(ESP_OK, scan());
    search("$ave");
    TEST_ASSERT_EQUAL_size_t(1, result.total);
    TEST_ASSERT_EQUAL_STRING("$ave Me", items[0].name);
}

static void test_a_long_name_loses_its_extension_before_it_is_cut(void)
{
    char name[200] = "01. ";
    char path[256];
    memset(name + 4, 'a', 150);
    name[154] = '\0';
    snprintf(path, sizeof(path), ROOT "/%s.flac", name);
    write_bytes(path, "no tags");
    TEST_ASSERT_EQUAL_INT(ESP_OK, scan());
    search("aaa");
    TEST_ASSERT_EQUAL_size_t(1, result.total);
    name[AKA_LIBRARY_NAME_BYTES - 1] = '\0';
    TEST_ASSERT_EQUAL_STRING(name, items[0].name);
}

static void test_rescan_reads_only_what_changed(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, scan());
    TEST_ASSERT_EQUAL_INT(ESP_OK, scan());
    assert_log("scan read=0 unchanged=3 removed=0 failed=0");
    assert_log("scan done tracks=3 albums=2 artists=2 ");
    search("one");
    TEST_ASSERT_EQUAL_STRING("Album", items[0].album);

    TEST_ASSERT_EQUAL_INT(0, unlink(ROOT "/top.mp3"));
    write_track(ROOT "/Music/a/two.mp3", "Second", "Artist", "Album", "2"); // other size
    write_track(ROOT "/new.mp3", "New", "Artist", "Album", "3");
    TEST_ASSERT_EQUAL_INT(ESP_OK, scan());
    assert_log("scan read=2 unchanged=1 removed=1 failed=0");
    assert_log("scan done tracks=3 albums=1 artists=1 ");
    search("second");
    TEST_ASSERT_EQUAL_size_t(1, result.total);
    search("top");
    TEST_ASSERT_EQUAL_size_t(0, result.total);
}

static void test_a_new_modification_time_is_a_change(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, scan());
    const struct utimbuf times = {.actime = OLD_TIME + 2, .modtime = OLD_TIME + 2};
    TEST_ASSERT_EQUAL_INT(0, utime(ROOT "/top.mp3", &times));
    TEST_ASSERT_EQUAL_INT(ESP_OK, scan());
    assert_log("scan read=1 unchanged=2 ");
}

static long index_bytes(void)
{
    struct stat info;
    TEST_ASSERT_EQUAL_INT(0, stat(INDEX, &info));
    return (long)info.st_size;
}

static void test_an_aborted_scan_leaves_the_index_as_it_was(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, scan());
    const long before = index_bytes();
    write_track(ROOT "/new.mp3", "New", "Artist", "Album", "3");
    card.cancel_after = 2;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE, scan());
    assert_log("scan aborted");
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "scan done"));
    TEST_ASSERT_EQUAL_INT(before, index_bytes());
    TEST_ASSERT_EQUAL_INT(-1, access(TEMP, F_OK));
}

static void test_a_missing_card_aborts(void)
{
    aka_lib_index_t *next = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE, aka_lib_scan("nowhere", NULL, &hooks, &next));
    assert_log("scan aborted");
}

static void test_a_folder_in_the_way_of_the_index(void)
{
    write_bytes(ROOT "/.aka", "a file, so the index cannot be saved");
    card.alive = false;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE, scan());
    card.alive = true;
    TEST_ASSERT_EQUAL_INT(ESP_OK, scan()); // the card is there: kept in memory
    assert_log("index not saved");
    assert_log("scan done tracks=3 ");
}

int main(void)
{
    enter_folder("aka_library_scan");
    UNITY_BEGIN();
    RUN_TEST(test_first_scan_reads_tags_and_writes_the_index);
    RUN_TEST(test_a_file_without_tags_gets_its_name_and_unknown);
    RUN_TEST(test_other_and_hidden_files_are_left_out);
    RUN_TEST(test_names_with_a_dollar_are_music_too);
    RUN_TEST(test_a_long_name_loses_its_extension_before_it_is_cut);
    RUN_TEST(test_rescan_reads_only_what_changed);
    RUN_TEST(test_a_new_modification_time_is_a_change);
    RUN_TEST(test_an_aborted_scan_leaves_the_index_as_it_was);
    RUN_TEST(test_a_missing_card_aborts);
    RUN_TEST(test_a_folder_in_the_way_of_the_index);
    return UNITY_END();
}
