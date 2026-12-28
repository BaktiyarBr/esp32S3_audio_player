// The queue file: lines, the limit of 5000 (E-6), damage and cut-off rewrites.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_scrobble_queue.h"
#include "host_log.h"
#include "unity.h"

#define PATH "card/.aka/scrobble.queue"

static aka_scrobble_queue_t queue;
static char work[AKA_SCROBBLE_WORK_BYTES];
static char titles[8][AKA_SCROBBLE_TEXT_BYTES];
static unsigned seen;

void setUp(void)
{
    mkdir("card", 0775);
    remove(PATH);
    remove(PATH ".new");
    aka_scrobble_queue_init(&queue, PATH, work);
    aka_host_log_reset();
    seen = 0;
}

void tearDown(void) {}

static aka_scrobble_entry_t entry(const char *title)
{
    aka_scrobble_entry_t made = {
        .artist = "Artist", .duration_s = 200, .start = 1700000000, .boot = 7, .played_s = 100};
    snprintf(made.title, sizeof(made.title), "%s", title);
    return made;
}

static void append(const char *title)
{
    const aka_scrobble_entry_t made = entry(title);
    TEST_ASSERT_EQUAL(ESP_OK, aka_scrobble_queue_append(&queue, &made));
}

static bool collect(void *ctx, uint32_t number, const aka_scrobble_entry_t *found)
{
    (void)ctx;
    (void)number;
    if (seen < 8) {
        snprintf(titles[seen], sizeof(titles[0]), "%s", found->title);
    }
    seen++;
    return true;
}

static void read_all(void)
{
    seen = 0;
    TEST_ASSERT_EQUAL(ESP_OK, aka_scrobble_queue_read(&queue, 0, collect, NULL));
}

static void test_a_line_survives_writing_and_reading(void)
{
    aka_scrobble_entry_t made = entry("Say \"hi\" \\ back\tnow \xc3\xa9");
    snprintf(made.album, sizeof(made.album), "Al}bum, \"x\":1");
    made.up_s = 12;
    made.done = 2;
    made.time_unknown = true;
    char line[AKA_SCROBBLE_LINE_BYTES];
    TEST_ASSERT_TRUE(aka_scrobble_entry_write(&made, line, sizeof(line)));
    TEST_ASSERT_NULL(strchr(line, '\n'));
    aka_scrobble_entry_t read;
    TEST_ASSERT_TRUE(aka_scrobble_entry_read(line, &read));
    TEST_ASSERT_EQUAL_STRING(made.title, read.title);
    TEST_ASSERT_EQUAL_STRING(made.album, read.album);
    TEST_ASSERT_EQUAL_INT64(made.start, read.start);
    TEST_ASSERT_EQUAL_UINT32(7, read.boot);
    TEST_ASSERT_EQUAL_UINT32(12, read.up_s);
    TEST_ASSERT_EQUAL(2, read.done);
    TEST_ASSERT_TRUE(read.time_unknown);
}

static void test_the_longest_entry_fits_a_line(void)
{
    aka_scrobble_entry_t made = {.duration_s = UINT32_MAX,
                                 .start = INT64_MIN,
                                 .boot = UINT32_MAX,
                                 .up_s = UINT32_MAX,
                                 .played_s = UINT32_MAX,
                                 .done = 255,
                                 .time_unknown = true};
    memset(made.artist, 1, sizeof(made.artist) - 1);
    memset(made.title, 1, sizeof(made.title) - 1);
    memset(made.album, 1, sizeof(made.album) - 1);
    char line[AKA_SCROBBLE_LINE_BYTES - 2];
    TEST_ASSERT_TRUE(aka_scrobble_entry_write(&made, line, sizeof(line)));
    aka_scrobble_entry_t read;
    TEST_ASSERT_TRUE(aka_scrobble_entry_read(line, &read));
    TEST_ASSERT_EQUAL_STRING(made.album, read.album);
}

static void test_damaged_lines_are_refused(void)
{
    aka_scrobble_entry_t read;
    TEST_ASSERT_FALSE(aka_scrobble_entry_read("", &read));
    TEST_ASSERT_FALSE(aka_scrobble_entry_read("{\"artist\":\"a\",\"title\":\"b", &read));
    TEST_ASSERT_FALSE(aka_scrobble_entry_read("{\"artist\":\"a\"}", &read));
    TEST_ASSERT_FALSE(aka_scrobble_entry_read("{\"artist\":\"a\",\"title\":\"b\"}x", &read));
}

static void test_appending_makes_the_folder_and_keeps_order(void)
{
    append("one");
    append("two");
    TEST_ASSERT_EQUAL_UINT32(2, queue.count);
    read_all();
    TEST_ASSERT_EQUAL(2, seen);
    TEST_ASSERT_EQUAL_STRING("one", titles[0]);
    TEST_ASSERT_EQUAL_STRING("two", titles[1]);
}

static void test_a_cut_off_line_does_not_spoil_the_next(void)
{
    append("one");
    FILE *file = fopen(PATH, "ab");
    fputs("{\"artist\":\"cu", file);
    fclose(file);
    aka_scrobble_queue_forget(&queue);
    append("two");
    read_all();
    TEST_ASSERT_EQUAL(2, seen);
    TEST_ASSERT_EQUAL_STRING("two", titles[1]);
}

static void test_5001_entries_drop_the_oldest(void)
{
    char title[32];
    for (int i = 0; i < AKA_SCROBBLE_QUEUE_MAX + 1; i++) {
        snprintf(title, sizeof(title), "t%d", i);
        append(title);
    }
    uint32_t gone = 0;
    TEST_ASSERT_EQUAL(ESP_OK, aka_scrobble_queue_trim(&queue, AKA_SCROBBLE_QUEUE_MAX, &gone));
    TEST_ASSERT_EQUAL_UINT32(1, gone);
    TEST_ASSERT_EQUAL_UINT32(AKA_SCROBBLE_QUEUE_MAX, queue.count);
    TEST_ASSERT_EQUAL_UINT32(1, queue.dropped);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "scrobble: queue full dropped=1"));
    read_all();
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_QUEUE_MAX, seen);
    TEST_ASSERT_EQUAL_STRING("t1", titles[0]);
}

static aka_scrobble_edit_t drop_first(void *ctx, uint32_t number, aka_scrobble_entry_t *found)
{
    (void)ctx;
    (void)found;
    return number == 0 ? AKA_SCROBBLE_DROP : AKA_SCROBBLE_KEEP;
}

static void test_rewrite_keeps_what_the_edit_keeps(void)
{
    append("one");
    append("two");
    TEST_ASSERT_EQUAL(ESP_OK, aka_scrobble_queue_rewrite(&queue, drop_first, NULL));
    TEST_ASSERT_EQUAL_UINT32(1, queue.count);
    read_all();
    TEST_ASSERT_EQUAL_STRING("two", titles[0]);
    TEST_ASSERT_NOT_EQUAL(0, access(PATH ".new", F_OK));
}

// Power lost between removing the old file and renaming the new one.
static void test_a_finished_new_file_is_taken(void)
{
    append("one");
    TEST_ASSERT_EQUAL(0, rename(PATH, PATH ".new"));
    aka_scrobble_queue_forget(&queue);
    read_all();
    TEST_ASSERT_EQUAL(1, seen);
}

// Power lost while the new file was written: the old one counts.
static void test_a_half_written_new_file_is_removed(void)
{
    append("one");
    FILE *file = fopen(PATH ".new", "wb");
    fputs("{\"art", file);
    fclose(file);
    aka_scrobble_queue_forget(&queue);
    read_all();
    TEST_ASSERT_EQUAL(1, seen);
    TEST_ASSERT_NOT_EQUAL(0, access(PATH ".new", F_OK));
}

static void test_without_a_card_nothing_is_written(void)
{
    aka_scrobble_queue_init(&queue, "no/card/here/scrobble.queue", work);
    const aka_scrobble_entry_t made = entry("one");
    TEST_ASSERT_NOT_EQUAL(ESP_OK, aka_scrobble_queue_append(&queue, &made));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_line_survives_writing_and_reading);
    RUN_TEST(test_the_longest_entry_fits_a_line);
    RUN_TEST(test_damaged_lines_are_refused);
    RUN_TEST(test_appending_makes_the_folder_and_keeps_order);
    RUN_TEST(test_a_cut_off_line_does_not_spoil_the_next);
    RUN_TEST(test_5001_entries_drop_the_oldest);
    RUN_TEST(test_rewrite_keeps_what_the_edit_keeps);
    RUN_TEST(test_a_finished_new_file_is_taken);
    RUN_TEST(test_a_half_written_new_file_is_removed);
    RUN_TEST(test_without_a_card_nothing_is_written);
    return UNITY_END();
}
