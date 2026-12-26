// The ls and cat commands, run against a temporary folder.
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "test_execute/capture.h"
#include "unity.h"

#define LINE_BYTES 512

// Under the working folder (the build folder for ctest): /tmp can be read-only.
static char dir[] = "aka_console_XXXXXX";
static char root[LINE_BYTES];

void setUp(void) {}
void tearDown(void) {}

static const char *path_of(const char *name)
{
    static char path[LINE_BYTES + 64];
    snprintf(path, sizeof(path), "%s/%s", root, name);
    return path;
}

static void write_file(const char *name, const char *content, size_t size)
{
    FILE *file = fopen(path_of(name), "w");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_size_t(size, fwrite(content, 1, size, file));
    fclose(file);
}

static const char *run(const char *command, const char *name)
{
    char line[LINE_BYTES * 2];
    snprintf(line, sizeof(line), "%s \"%s\"", command, path_of(name));
    return run_line(line);
}

static void test_ls_prints_size_and_name_of_each_entry(void)
{
    const char *output = run("ls", "list");

    TEST_ASSERT_NOT_NULL(strstr(output, "ls: 3 three.txt\n"));
    TEST_ASSERT_NOT_NULL(strstr(output, "ls: 0 empty\n"));
    TEST_ASSERT_NOT_NULL(strstr(output, "OK\n"));
}

static void test_ls_of_a_file_prints_that_file(void)
{
    TEST_ASSERT_EQUAL_STRING("ls: 3 three.txt\nOK\n", run("ls", "list/three.txt"));
}

static void test_cat_adds_the_missing_newline(void)
{
    TEST_ASSERT_EQUAL_STRING("abc\nOK\n", run("cat", "list/three.txt"));
}

static void test_cat_keeps_lines_as_they_are(void)
{
    write_file("lines.txt", "one\n\ntwo\n", 9);

    TEST_ASSERT_EQUAL_STRING("one\n\ntwo\nOK\n", run("cat", "lines.txt"));
}

static void test_cat_of_an_empty_file_prints_only_the_result(void)
{
    TEST_ASSERT_EQUAL_STRING("OK\n", run("cat", "list/empty"));
}

static void test_cat_stops_after_4096_bytes(void)
{
    static char content[6000];
    memset(content, 'a', sizeof(content));
    write_file("big.txt", content, sizeof(content));

    const char *output = run("cat", "big.txt");

    TEST_ASSERT_EQUAL_size_t(4096 + strlen("\nOK\n"), strlen(output));
    TEST_ASSERT_EQUAL_STRING("\nOK\n", output + 4096);
}

static void test_cat_prints_a_file_of_many_pieces_unchanged(void)
{
    static char content[3000];
    for (size_t i = 0; i < sizeof(content); i++) {
        content[i] = i % 70 == 69 || i == sizeof(content) - 1 ? '\n' : 'b';
    }
    write_file("long.txt", content, sizeof(content));

    const char *output = run("cat", "long.txt");

    TEST_ASSERT_EQUAL_MEMORY(content, output, sizeof(content));
    TEST_ASSERT_EQUAL_STRING("OK\n", output + sizeof(content));
}

static void test_missing_path_is_not_found(void)
{
    TEST_ASSERT_EQUAL_STRING("ERR not found\n", run("cat", "nosuch"));
    TEST_ASSERT_EQUAL_STRING("ERR not found\n", run("ls", "nosuch"));
}

static void test_ls_of_an_empty_folder_prints_only_the_result(void)
{
    TEST_ASSERT_EQUAL_INT(0, mkdir(path_of("bare"), 0700));

    const char *output = run("ls", "bare");
    remove(path_of("bare"));

    TEST_ASSERT_EQUAL_STRING("OK\n", output);
}

// Like the mount point of a card that is not mounted: stat() still says folder.
static void test_ls_of_a_folder_that_cannot_be_opened_is_an_error(void)
{
    if (geteuid() == 0) {
        TEST_IGNORE_MESSAGE("root can open any folder");
    }
    TEST_ASSERT_EQUAL_INT(0, mkdir(path_of("locked"), 0));

    const char *output = run("ls", "locked");
    remove(path_of("locked"));

    TEST_ASSERT_EQUAL_STRING("ERR cannot open\n", output);
}

static void test_cat_of_a_folder_is_not_a_file(void)
{
    TEST_ASSERT_EQUAL_STRING("ERR not a file\n", run("cat", "list"));
}

static void test_usage_without_a_path(void)
{
    TEST_ASSERT_EQUAL_STRING("ERR usage: cat <path>\n", run_line("cat"));
    TEST_ASSERT_EQUAL_STRING("ERR usage: ls <path>\n", run_line("ls a b"));
}

int main(void)
{
    if (mkdtemp(dir) == NULL) {
        return 1;
    }
    snprintf(root, sizeof(root), "%s", dir);
    mkdir(path_of("list"), 0700);
    write_file("list/three.txt", "abc", 3);
    write_file("list/empty", "", 0);

    UNITY_BEGIN();
    RUN_TEST(test_ls_prints_size_and_name_of_each_entry);
    RUN_TEST(test_ls_of_a_file_prints_that_file);
    RUN_TEST(test_cat_adds_the_missing_newline);
    RUN_TEST(test_cat_keeps_lines_as_they_are);
    RUN_TEST(test_cat_of_an_empty_file_prints_only_the_result);
    RUN_TEST(test_cat_stops_after_4096_bytes);
    RUN_TEST(test_cat_prints_a_file_of_many_pieces_unchanged);
    RUN_TEST(test_missing_path_is_not_found);
    RUN_TEST(test_ls_of_an_empty_folder_prints_only_the_result);
    RUN_TEST(test_ls_of_a_folder_that_cannot_be_opened_is_an_error);
    RUN_TEST(test_cat_of_a_folder_is_not_a_file);
    RUN_TEST(test_usage_without_a_path);

    remove(path_of("list/three.txt"));
    remove(path_of("list/empty"));
    remove(path_of("list"));
    remove(path_of("lines.txt"));
    remove(path_of("big.txt"));
    remove(path_of("long.txt"));
    remove(root);
    return UNITY_END();
}
