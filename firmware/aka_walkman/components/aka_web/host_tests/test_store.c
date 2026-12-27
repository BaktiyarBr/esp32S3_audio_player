// Upload, delete, move and copy on a real folder tree.
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_web_store.h"
#include "unity.h"

static char buffer[8];

void setUp(void)
{
    TEST_ASSERT_EQUAL_INT(0, system("rm -rf work && mkdir work"));
}

void tearDown(void) {}

static void put(const char *path, const char *text)
{
    FILE *file = fopen(path, "w");
    TEST_ASSERT_NOT_NULL_MESSAGE(file, path);
    TEST_ASSERT_EQUAL_size_t(strlen(text), fwrite(text, 1, strlen(text), file));
    TEST_ASSERT_EQUAL_INT(0, fclose(file));
}

static void holds(const char *path, const char *text)
{
    char got[64] = "";
    FILE *file = fopen(path, "r");
    TEST_ASSERT_NOT_NULL_MESSAGE(file, path);
    const size_t length = fread(got, 1, sizeof(got) - 1, file);
    fclose(file);
    got[length] = '\0';
    TEST_ASSERT_EQUAL_STRING_MESSAGE(text, got, path);
}

static bool there(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0;
}

static aka_web_upload_t upload;

static void send_file(const char *path, const char *text, bool expect_created)
{
    bool created = !expect_created;
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_upload_begin(&upload, path));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_upload_write(&upload, text, strlen(text)));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_upload_finish(&upload, &created));
    TEST_ASSERT_EQUAL_INT(expect_created, created);
}

static void test_uploads_a_file_and_replaces_it(void)
{
    send_file("work/a.bin", "one", true);
    holds("work/a.bin", "one");
    send_file("work/a.bin", "two", false);
    holds("work/a.bin", "two");
    TEST_ASSERT_FALSE(there("work/.aka-upload.part"));
    TEST_ASSERT_FALSE(there("work/.aka-replaced.part"));
}

static void test_a_broken_upload_leaves_nothing(void)
{
    put("work/a.bin", "old");
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_upload_begin(&upload, "work/a.bin"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_upload_write(&upload, "ne", 2));
    holds("work/a.bin", "old");
    aka_web_upload_abort(&upload);
    holds("work/a.bin", "old");
    TEST_ASSERT_FALSE(there("work/.aka-upload.part"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_upload_begin(&upload, "work/new.bin"));
    aka_web_upload_abort(&upload);
    TEST_ASSERT_FALSE(there("work/new.bin"));
    TEST_ASSERT_FALSE(there("work/.aka-upload.part"));
    aka_web_upload_abort(&upload); // twice does no harm
}

static void test_upload_needs_a_folder_and_a_name(void)
{
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_NO_PARENT,
                          aka_web_upload_begin(&upload, "work/none/a.bin"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_EXISTS, aka_web_upload_begin(&upload, "work"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_NOT_ALLOWED,
                          aka_web_upload_begin(&upload, "work/.aka-upload.part"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_NOT_ALLOWED, aka_web_upload_begin(&upload, "/sdcard"));
}

static void test_deletes_a_tree(void)
{
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_fs_mkdir("work/d"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_fs_mkdir("work/d/e"));
    put("work/d/e/f", "x");
    put("work/d/g", "y");
    put("work/keep", "z");
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_fs_delete("work/d"));
    TEST_ASSERT_FALSE(there("work/d"));
    TEST_ASSERT_TRUE(there("work/keep"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_NOT_FOUND, aka_web_fs_delete("work/d"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_NOT_ALLOWED, aka_web_fs_delete("/sdcard"));
}

static void test_stops_when_told(void)
{
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_fs_mkdir("work/d"));
    put("work/d/f", "x");
    aka_web_store_stop(true);
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_ERROR, aka_web_fs_delete("work/d"));
    aka_web_store_stop(false);
    TEST_ASSERT_TRUE(there("work/d/f"));
}

static void test_mkdir_reports_what_is_wrong(void)
{
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_NO_PARENT, aka_web_fs_mkdir("work/a/b"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_EXISTS, aka_web_fs_mkdir("work"));
}

static void test_moves(void)
{
    bool created = false;
    put("work/a", "a");
    put("work/b", "b");
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_EXISTS, aka_web_fs_move("work/a", "work/b", false, &created));
    holds("work/b", "b");
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_fs_move("work/a", "work/b", true, &created));
    TEST_ASSERT_FALSE(created);
    holds("work/b", "a");
    TEST_ASSERT_FALSE(there("work/a"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_fs_move("work/b", "work/c", false, &created));
    TEST_ASSERT_TRUE(created);
    TEST_ASSERT_FALSE(there("work/.aka-replaced.part"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_NOT_FOUND,
                          aka_web_fs_move("work/none", "work/d", true, &created));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_NO_PARENT,
                          aka_web_fs_move("work/c", "work/none/d", true, &created));
    holds("work/c", "a");
}

static void test_never_moves_a_folder_into_itself_or_over_its_holder(void)
{
    bool created = false;
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_fs_mkdir("work/d"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_fs_mkdir("work/d/e"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_NOT_ALLOWED,
                          aka_web_fs_move("work/d", "work/d/e/f", true, &created));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_NOT_ALLOWED,
                          aka_web_fs_move("work/d/e", "work/d", true, &created));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_NOT_ALLOWED,
                          aka_web_fs_copy("work/d", "work/D/e", true, false, &created, buffer,
                                          sizeof(buffer)));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_NOT_ALLOWED,
                          aka_web_fs_move("work/d", "work/d", true, &created));
    TEST_ASSERT_TRUE(there("work/d/e"));
}

static void test_copies_a_tree(void)
{
    bool created = false;
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_fs_mkdir("work/d"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_fs_mkdir("work/d/e"));
    put("work/d/e/f", "longer than the buffer");
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK,
                          aka_web_fs_copy("work/d", "work/g", false, false, &created, buffer,
                                          sizeof(buffer)));
    TEST_ASSERT_TRUE(created);
    holds("work/g/e/f", "longer than the buffer");
    holds("work/d/e/f", "longer than the buffer");
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_EXISTS,
                          aka_web_fs_copy("work/d", "work/g", false, false, &created, buffer,
                                          sizeof(buffer)));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK,
                          aka_web_fs_copy("work/d", "work/g", true, true, &created, buffer,
                                          sizeof(buffer)));
    TEST_ASSERT_FALSE(there("work/g/e")); // shallow: the folder alone
    TEST_ASSERT_FALSE(there("work/.aka-upload.part"));
}

// Like FAT: opens ".aka" as "~1.aka" too, and a long name by its short one.
static bool fat_exists(const char *path)
{
    return there(path) || strcmp(path, "work/~1.aka") == 0
           || strcmp(path, "work/LONGSO~1.FLA") == 0 || strcmp(path, "work/MYMUSI~1") == 0;
}

static void test_a_name_has_to_be_spelled_as_listed(void)
{
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_fs_mkdir("work/.aka"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_FS_OK, aka_web_fs_mkdir("work/My Music"));
    put("work/My Music/long song.flac", "x");
    TEST_ASSERT_TRUE(aka_web_store_spelled("work", "work", fat_exists));
    TEST_ASSERT_TRUE(aka_web_store_spelled("work", "work/My Music/long song.flac", fat_exists));
    TEST_ASSERT_TRUE(aka_web_store_spelled("work", "work/My Music/new.flac", fat_exists));
    TEST_ASSERT_TRUE(aka_web_store_spelled("work", "work/new/deeper", fat_exists));
    TEST_ASSERT_FALSE(aka_web_store_spelled("work", "work/~1.aka", fat_exists));
    TEST_ASSERT_FALSE(aka_web_store_spelled("work", "work/~1.aka/fav.txt", fat_exists));
    TEST_ASSERT_FALSE(aka_web_store_spelled("work", "work/LONGSO~1.FLA", fat_exists));
    TEST_ASSERT_FALSE(aka_web_store_spelled("work", "work/MYMUSI~1/x", fat_exists));
    TEST_ASSERT_FALSE(aka_web_store_spelled("work", "elsewhere/x", fat_exists));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_uploads_a_file_and_replaces_it);
    RUN_TEST(test_a_broken_upload_leaves_nothing);
    RUN_TEST(test_upload_needs_a_folder_and_a_name);
    RUN_TEST(test_deletes_a_tree);
    RUN_TEST(test_stops_when_told);
    RUN_TEST(test_mkdir_reports_what_is_wrong);
    RUN_TEST(test_moves);
    RUN_TEST(test_never_moves_a_folder_into_itself_or_over_its_holder);
    RUN_TEST(test_copies_a_tree);
    RUN_TEST(test_a_name_has_to_be_spelled_as_listed);
    return UNITY_END();
}
