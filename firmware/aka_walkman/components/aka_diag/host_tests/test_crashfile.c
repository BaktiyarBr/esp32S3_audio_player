// The crash files, in a folder of the test's own.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_diag_priv.h"
#include "unity.h"

#define DIR_NAME "crash_dir"

static const aka_diag_crash_t CRASH = {
    .reason = "Guru Meditation Error: LoadProhibited",
    .task = "console",
    .pc = 0x42001234,
    .has_vaddr = true,
    .backtrace = {0x42001234, 0x42005678},
    .depth = 2,
    .uptime_s = 12,
    .fw = "1.2.3",
    .elf = "abcdef012",
};

static void remove_all(void)
{
    uint32_t numbers[16];
    const size_t count = aka_diag_crash_numbers(DIR_NAME, numbers, 16);
    for (size_t i = 0; i < count; i++) {
        char path[64];
        aka_diag_crash_path(DIR_NAME, numbers[i], path, sizeof(path));
        (void)remove(path);
    }
    (void)rmdir(DIR_NAME);
}

void setUp(void)
{
    remove_all();
}

void tearDown(void)
{
    remove_all();
}

static const char *read_file(uint32_t number)
{
    static char text[1024];
    char path[64];
    aka_diag_crash_path(DIR_NAME, number, path, sizeof(path));
    FILE *file = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL(file);
    const size_t size = fread(text, 1, sizeof(text) - 1, file);
    text[size] = '\0';
    fclose(file);
    return text;
}

static void test_first_file(void)
{
    TEST_ASSERT_EQUAL_UINT32(1, aka_diag_crash_save(DIR_NAME, &CRASH));
    TEST_ASSERT_EQUAL_STRING("crash: 1\n"
                             "reason: Guru Meditation Error: LoadProhibited\n"
                             "task: console\n"
                             "pc: 0x42001234\n"
                             "vaddr: 0x00000000\n"
                             "backtrace: 0x42001234 0x42005678\n"
                             "uptime_s: 12\n"
                             "fw: 1.2.3\n"
                             "elf: abcdef012\n",
                             read_file(1));
}

static void test_unknown_uptime_and_broken_backtrace(void)
{
    aka_diag_crash_t crash = CRASH;
    crash.uptime_s = AKA_DIAG_UPTIME_UNKNOWN;
    crash.corrupted = true;
    crash.has_vaddr = false;
    TEST_ASSERT_EQUAL_UINT32(1, aka_diag_crash_save(DIR_NAME, &crash));
    const char *text = read_file(1);
    TEST_ASSERT_NOT_NULL(strstr(text, "uptime_s: unknown\n"));
    TEST_ASSERT_NOT_NULL(strstr(text, "0x42005678 (corrupted)\n"));
    TEST_ASSERT_NULL(strstr(text, "vaddr"));
}

static void test_only_the_last_five_are_kept(void)
{
    for (int i = 0; i < 12; i++) {
        TEST_ASSERT_EQUAL_UINT32(i + 1, aka_diag_crash_save(DIR_NAME, &CRASH));
    }
    uint32_t numbers[16];
    TEST_ASSERT_EQUAL_size_t(5, aka_diag_crash_numbers(DIR_NAME, numbers, 16));
    const uint32_t expected[] = {8, 9, 10, 11, 12};
    TEST_ASSERT_EQUAL_UINT32_ARRAY(expected, numbers, 5);
}

static void touch(const char *name)
{
    char path[64];
    snprintf(path, sizeof(path), DIR_NAME "/%s", name);
    FILE *file = fopen(path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    fclose(file);
}

static void test_other_files_are_left_alone(void)
{
    TEST_ASSERT_EQUAL_INT(0, mkdir(DIR_NAME, 0775));
    const char *others[] = {"library.db", "crash-.txt", "crash-01.txt", "crash-2.bak",
                            "crash-3.txt.old"};
    for (size_t i = 0; i < 5; i++) {
        touch(others[i]);
    }
    touch("CRASH-7.TXT"); // FAT may give it like this
    uint32_t numbers[8];
    TEST_ASSERT_EQUAL_size_t(1, aka_diag_crash_numbers(DIR_NAME, numbers, 8));
    TEST_ASSERT_EQUAL_UINT32(7, numbers[0]);
    TEST_ASSERT_EQUAL_UINT32(8, aka_diag_crash_save(DIR_NAME, &CRASH));
    for (size_t i = 0; i < 5; i++) {
        char path[64];
        snprintf(path, sizeof(path), DIR_NAME "/%s", others[i]);
        TEST_ASSERT_EQUAL_INT(0, remove(path));
    }
    char path[64];
    snprintf(path, sizeof(path), DIR_NAME "/CRASH-7.TXT");
    TEST_ASSERT_EQUAL_INT(0, remove(path));
}

static void test_reason_of_a_file(void)
{
    TEST_ASSERT_EQUAL_UINT32(1, aka_diag_crash_save(DIR_NAME, &CRASH));
    char reason[AKA_DIAG_REASON_BYTES];
    aka_diag_crash_reason(DIR_NAME, 1, reason, sizeof(reason));
    TEST_ASSERT_EQUAL_STRING("Guru Meditation Error: LoadProhibited", reason);
    aka_diag_crash_reason(DIR_NAME, 2, reason, sizeof(reason));
    TEST_ASSERT_EQUAL_STRING("?", reason);
}

static void test_a_folder_that_cannot_be_made(void)
{
    TEST_ASSERT_EQUAL_UINT32(0, aka_diag_crash_save("no/such/folder", &CRASH));
}

static void test_cause_names(void)
{
    TEST_ASSERT_EQUAL_STRING("LoadProhibited", aka_diag_cause_name(28));
    TEST_ASSERT_EQUAL_STRING("StoreProhibited", aka_diag_cause_name(29));
    TEST_ASSERT_EQUAL_STRING("Unknown exception", aka_diag_cause_name(99));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_first_file);
    RUN_TEST(test_unknown_uptime_and_broken_backtrace);
    RUN_TEST(test_only_the_last_five_are_kept);
    RUN_TEST(test_other_files_are_left_alone);
    RUN_TEST(test_reason_of_a_file);
    RUN_TEST(test_a_folder_that_cannot_be_made);
    RUN_TEST(test_cause_names);
    return UNITY_END();
}
