// The local FatFs copy (components/fatfs) on a RAM disk formatted as exFAT.
#include <string.h>

#include "ff.h"
#include "unity.h"

#define DRIVE "0:"
#define NAME "Dvořák – Ünïcode テスト, a long file name.flac"
#define FILE_PATH DRIVE "/" NAME
#define DATA_BYTES 70000 // several clusters

static FATFS fs;
static BYTE work[4096];
static BYTE written[DATA_BYTES];
static BYTE read_back[DATA_BYTES];

void setUp(void) {}

void tearDown(void) {}

static void test_utf8_file_on_exfat(void)
{
    const MKFS_PARM options = {.fmt = FM_EXFAT};
    FIL file = {0}; // FatFs allocates the file's buffer only if it has none
    UINT count = 0;
    for (int i = 0; i < DATA_BYTES; i++) {
        written[i] = (BYTE)(i * 31 + i / 256);
    }

    TEST_ASSERT_EQUAL_INT(FR_OK, f_mkfs(DRIVE, &options, work, sizeof(work)));
    TEST_ASSERT_EQUAL_INT(FR_OK, f_mount(&fs, DRIVE, 1));
    TEST_ASSERT_EQUAL_INT(FS_EXFAT, fs.fs_type);
    TEST_ASSERT_EQUAL_INT(FR_OK, f_open(&file, FILE_PATH, FA_WRITE | FA_CREATE_NEW));
    TEST_ASSERT_EQUAL_INT(FR_OK, f_write(&file, written, DATA_BYTES, &count));
    TEST_ASSERT_EQUAL_UINT(DATA_BYTES, count);
    TEST_ASSERT_EQUAL_INT(FR_OK, f_close(&file));
    TEST_ASSERT_EQUAL_INT(FR_OK, f_mount(NULL, DRIVE, 0));

    TEST_ASSERT_EQUAL_INT(FR_OK, f_mount(&fs, DRIVE, 1));
    TEST_ASSERT_EQUAL_INT(FR_OK, f_open(&file, FILE_PATH, FA_READ));
    TEST_ASSERT_EQUAL_INT(FR_OK, f_read(&file, read_back, DATA_BYTES, &count));
    TEST_ASSERT_EQUAL_UINT(DATA_BYTES, count);
    TEST_ASSERT_EQUAL_INT(FR_OK, f_close(&file));
    TEST_ASSERT_EQUAL_MEMORY(written, read_back, DATA_BYTES);

    FF_DIR dir = {0};
    FILINFO info;
    TEST_ASSERT_EQUAL_INT(FR_OK, f_opendir(&dir, DRIVE "/"));
    TEST_ASSERT_EQUAL_INT(FR_OK, f_readdir(&dir, &info));
    TEST_ASSERT_EQUAL_STRING(NAME, info.fname);
    TEST_ASSERT_EQUAL_INT(FR_OK, f_closedir(&dir));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_utf8_file_on_exfat);
    return UNITY_END();
}
