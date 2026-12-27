// The position store (E-1) and which files are spoken.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "spk_path.h"
#include "spk_store.h"
#include "unity.h"

#define ROOT "card"
#define BOOK "/card/Audiobooks/book.mp3"
#define MINUTE 60000u

// The store wants absolute paths: <cwd>/card.
static char root[256];
static char book[320];

void setUp(void)
{
    char cwd[200];
    TEST_ASSERT_NOT_NULL(getcwd(cwd, sizeof(cwd)));
    snprintf(root, sizeof(root), "%s/" ROOT, cwd);
    snprintf(book, sizeof(book), "%s/Audiobooks/book.mp3", root);
    (void)mkdir(root, 0775);
    char name[320];
    snprintf(name, sizeof(name), "%s/.aka/positions.db", root);
    (void)remove(name);
    snprintf(name, sizeof(name), "%s/.aka/positions.new", root);
    (void)remove(name);
}

void tearDown(void)
{
}

static void put(const char *path, uint64_t size, uint32_t pos, uint32_t duration)
{
    const spk_pos_t stored = spk_pos_make(size, pos, duration);
    TEST_ASSERT_EQUAL_INT(ESP_OK, spk_store_put(root, path, &stored));
}

static void test_a_saved_position_comes_back_5_s_earlier(void)
{
    put(book, 1000, 20000, 10 * MINUTE);
    spk_pos_t pos;
    TEST_ASSERT_EQUAL_INT(ESP_OK, spk_store_get(root, book, 1000, &pos));
    TEST_ASSERT_EQUAL_UINT32(20000, pos.position_ms);
    TEST_ASSERT_EQUAL_UINT32(10 * MINUTE, pos.duration_ms);
    TEST_ASSERT_FALSE(pos.finished);
    TEST_ASSERT_EQUAL_UINT32(15000, spk_pos_resume_ms(&pos));
}

static void test_near_the_start_it_resumes_at_the_start(void)
{
    const spk_pos_t pos = spk_pos_make(1, 3000, 10 * MINUTE);
    TEST_ASSERT_EQUAL_UINT32(0, spk_pos_resume_ms(&pos));
}

static void test_a_file_of_another_size_is_ignored(void)
{
    put(book, 1000, 20000, 10 * MINUTE);
    spk_pos_t pos;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, spk_store_get(root, book, 1001, &pos));
}

static void test_29_s_from_the_end_is_finished(void)
{
    const spk_pos_t near = spk_pos_make(1, 10 * MINUTE - 29000, 10 * MINUTE);
    TEST_ASSERT_TRUE(near.finished);
    TEST_ASSERT_EQUAL_UINT32(0, spk_pos_resume_ms(&near));
    TEST_ASSERT_FALSE(spk_pos_make(1, 10 * MINUTE - 31000, 10 * MINUTE).finished);
    TEST_ASSERT_FALSE(spk_pos_make(1, 5000, 0).finished); // length unknown
}

static int entries;

static void count(void *ctx, const char *path, const spk_pos_t *pos)
{
    (void)ctx;
    (void)path;
    (void)pos;
    entries++;
}

static void test_one_entry_for_each_file(void)
{
    put("/a.mp3", 1, 1000, 0);
    put("/b.mp3", 2, 2000, 0);
    put("/a.mp3", 1, 3000, 0);
    spk_pos_t pos;
    TEST_ASSERT_EQUAL_INT(ESP_OK, spk_store_get(root, "/a.mp3", 1, &pos));
    TEST_ASSERT_EQUAL_UINT32(3000, pos.position_ms);
    entries = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, spk_store_each(root, count, NULL));
    TEST_ASSERT_EQUAL_INT(2, entries);
}

static void test_the_oldest_are_forgotten(void)
{
    for (int i = 0; i < SPK_STORE_MAX + 2; i++) {
        char path[32];
        snprintf(path, sizeof(path), "/%d.mp3", i);
        put(path, 1, 1000, 0);
    }
    spk_pos_t pos;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, spk_store_get(root, "/1.mp3", 1, &pos));
    TEST_ASSERT_EQUAL_INT(ESP_OK, spk_store_get(root, "/2.mp3", 1, &pos));
    entries = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, spk_store_each(root, count, NULL));
    TEST_ASSERT_EQUAL_INT(SPK_STORE_MAX, entries);
}

// Power cut after the old file was removed: the new one takes its place. A cut
// while the new one was written leaves the old one as it was.
static void test_a_power_cut_leaves_the_old_or_the_new_file(void)
{
    put(book, 1000, 20000, 0);
    char db[320];
    char fresh[320];
    snprintf(db, sizeof(db), "%s/.aka/positions.db", root);
    snprintf(fresh, sizeof(fresh), "%s/.aka/positions.new", root);
    TEST_ASSERT_EQUAL_INT(0, rename(db, fresh));
    spk_pos_t pos;
    TEST_ASSERT_EQUAL_INT(ESP_OK, spk_store_get(root, book, 1000, &pos));
    TEST_ASSERT_EQUAL_UINT32(20000, pos.position_ms);

    FILE *half = fopen(fresh, "w");
    TEST_ASSERT_NOT_NULL(half);
    fputs("1000\t999", half);
    fclose(half);
    TEST_ASSERT_EQUAL_INT(ESP_OK, spk_store_get(root, book, 1000, &pos));
    TEST_ASSERT_EQUAL_UINT32(20000, pos.position_ms);
}

static void write_file(const char *name)
{
    FILE *file = fopen(name, "w");
    TEST_ASSERT_NOT_NULL(file);
    fclose(file);
}

static void test_which_files_are_spoken(void)
{
    TEST_ASSERT_TRUE(spk_path_spoken("/sdcard", "/sdcard/Podcasts/test.flac"));
    TEST_ASSERT_TRUE(spk_path_spoken("/sdcard", "/sdcard/audiobooks/a/b.m4b"));
    TEST_ASSERT_FALSE(spk_path_spoken("/sdcard", "/sdcard/Music/Podcasts.mp3"));
    TEST_ASSERT_FALSE(spk_path_spoken("/sdcard", "/sdcard/test.flac"));
    TEST_ASSERT_FALSE(spk_path_spoken("/sdcard", ""));

    char folder[320];
    char inside[360];
    char path[400];
    snprintf(folder, sizeof(folder), "%s/talks", root);
    snprintf(inside, sizeof(inside), "%s/2024", folder);
    (void)mkdir(folder, 0775);
    (void)mkdir(inside, 0775);
    snprintf(path, sizeof(path), "%s/x.mp3", inside);
    TEST_ASSERT_FALSE(spk_path_spoken(root, path));
    char marker[360];
    snprintf(marker, sizeof(marker), "%s/.spoken", folder);
    write_file(marker);
    TEST_ASSERT_TRUE(spk_path_spoken(root, path));
    TEST_ASSERT_EQUAL_INT(0, remove(marker));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_saved_position_comes_back_5_s_earlier);
    RUN_TEST(test_near_the_start_it_resumes_at_the_start);
    RUN_TEST(test_a_file_of_another_size_is_ignored);
    RUN_TEST(test_29_s_from_the_end_is_finished);
    RUN_TEST(test_one_entry_for_each_file);
    RUN_TEST(test_the_oldest_are_forgotten);
    RUN_TEST(test_a_power_cut_leaves_the_old_or_the_new_file);
    RUN_TEST(test_which_files_are_spoken);
    return UNITY_END();
}
