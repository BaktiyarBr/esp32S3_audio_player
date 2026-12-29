// The mount wrapper of aka_msc_guard.c on FAT32 and exFAT images made by the
// FatFs the firmware uses: a set dirty flag is cleared and logged, a clean
// image is not written to.
#include <string.h>

#include "aka_msc_guard.h"
#include "aka_msc_session.h"
#include "aka_sd.h"
#include "aka_sd_port.h"
#include "ff.h"
#include "host_log.h"
#include "image.h"
#include "unity.h"

#define DRIVE "0:"
#define FILE_PATH DRIVE "/song.txt"
#define TEXT "still here"
#define LOG_LINE "W sd: dirty bit cleared"

#define EXFAT_FLAGS_AT 106
#define FAT32_STATE_AT 65
#define ENTRY_1_HIGH 7

esp_err_t __wrap_aka_sd_mount(void);
bool __wrap_aka_sd_is_mounted(void);
esp_err_t __wrap_aka_sd_port_fs_mount(aka_sd_card_info_t *info);

static FATFS fs;
static BYTE work[4096];
static bool owned;
static int real_mounts;

// ---------------- what the wrappers wrap ----------------

bool aka_msc_session_owns_card(void)
{
    return owned;
}

esp_err_t __real_aka_sd_mount(void)
{
    real_mounts++;
    return ESP_OK;
}

bool __real_aka_sd_is_mounted(void)
{
    return true;
}

esp_err_t __real_aka_sd_port_fs_mount(aka_sd_card_info_t *info)
{
    if (f_mount(&fs, DRIVE, 1) != FR_OK) {
        return ESP_FAIL;
    }
    info->size_mb = IMAGE_SECTORS / 2048;
    return ESP_OK;
}

// ---------------- helpers ----------------

void setUp(void)
{
    owned = false;
    real_mounts = 0;
}

void tearDown(void)
{
    (void)f_mount(NULL, DRIVE, 0);
}

static void mount(void)
{
    aka_sd_card_info_t info = {0};
    aka_host_log_reset();
    image_writes = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, __wrap_aka_sd_port_fs_mount(&info));
}

static void unmount(void)
{
    TEST_ASSERT_EQUAL_INT(FR_OK, f_mount(NULL, DRIVE, 0));
}

static void make_volume(BYTE format)
{
    const MKFS_PARM options = {.fmt = format, .au_size = IMAGE_SECTOR_BYTES};
    FIL file = {0};
    UINT count = 0;
    memset(image, 0, sizeof(image));
    TEST_ASSERT_EQUAL_INT(FR_OK, f_mkfs(DRIVE, &options, work, sizeof(work)));
    TEST_ASSERT_EQUAL_INT(FR_OK, f_mount(&fs, DRIVE, 1));
    TEST_ASSERT_EQUAL_INT(format == FM_EXFAT ? FS_EXFAT : FS_FAT32, fs.fs_type);
    TEST_ASSERT_EQUAL_INT(FR_OK, f_open(&file, FILE_PATH, FA_WRITE | FA_CREATE_NEW));
    TEST_ASSERT_EQUAL_INT(FR_OK, f_write(&file, TEXT, sizeof(TEXT), &count));
    TEST_ASSERT_EQUAL_INT(FR_OK, f_close(&file));
    unmount();
}

// The mount that follows finds the flag, clears it and says so.
static void expect_cleared(void)
{
    mount();
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), LOG_LINE));
    TEST_ASSERT_TRUE(aka_msc_guard_take_not_ejected());
    TEST_ASSERT_FALSE(aka_msc_guard_take_not_ejected()); // once
}

static void expect_untouched(void)
{
    mount();
    TEST_ASSERT_EQUAL_INT(0, image_writes);
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "dirty"));
    TEST_ASSERT_FALSE(aka_msc_guard_take_not_ejected());
}

static void expect_file(void)
{
    FIL file = {0};
    char text[sizeof(TEXT)] = {0};
    UINT count = 0;
    TEST_ASSERT_EQUAL_INT(FR_OK, f_open(&file, FILE_PATH, FA_READ));
    TEST_ASSERT_EQUAL_INT(FR_OK, f_read(&file, text, sizeof(text), &count));
    TEST_ASSERT_EQUAL_STRING(TEXT, text);
    TEST_ASSERT_EQUAL_INT(FR_OK, f_close(&file));
}

// ---------------- tests ----------------

static void test_clean_images_are_not_written(void)
{
    const BYTE formats[] = {FM_EXFAT, FM_FAT32};
    for (int i = 0; i < 2; i++) {
        make_volume(formats[i]);
        expect_untouched();
        unmount();
    }
}

static void test_exfat_volume_dirty_is_cleared(void)
{
    make_volume(FM_EXFAT);
    mount();
    const LBA_t boot = fs.volbase;
    unmount();
    static unsigned char before[IMAGE_SECTOR_BYTES];
    memcpy(before, image[boot], sizeof(before));
    image[boot][EXFAT_FLAGS_AT] |= 0x02;

    expect_cleared();
    TEST_ASSERT_EQUAL_MEMORY(before, image[boot], sizeof(before));
    TEST_ASSERT_EQUAL_INT(1, image_writes);
    expect_file();
    unmount();
    expect_untouched();
}

// Linux and Windows set a bit in the boot sector; Windows also one in the FAT.
static void fat32_case(bool in_boot_sector, bool in_fat)
{
    make_volume(FM_FAT32);
    mount();
    const LBA_t boot = fs.volbase;
    const LBA_t fat = fs.fatbase;
    unmount();
    static unsigned char boot_before[IMAGE_SECTOR_BYTES];
    static unsigned char fat_before[IMAGE_SECTOR_BYTES];
    memcpy(boot_before, image[boot], sizeof(boot_before));
    memcpy(fat_before, image[fat], sizeof(fat_before));
    TEST_ASSERT_TRUE((fat_before[ENTRY_1_HIGH] & 0x08) != 0);
    if (in_boot_sector) {
        image[boot][FAT32_STATE_AT] |= 0x01;
    }
    if (in_fat) {
        image[fat][ENTRY_1_HIGH] &= (unsigned char)~0x08;
    }

    expect_cleared();
    TEST_ASSERT_EQUAL_MEMORY(boot_before, image[boot], sizeof(boot_before));
    TEST_ASSERT_EQUAL_MEMORY(fat_before, image[fat], sizeof(fat_before));
    expect_file();
    unmount();
    expect_untouched();
}

static void test_fat32_boot_sector_mark(void)
{
    fat32_case(true, false);
}

static void test_fat32_fat_mark(void)
{
    fat32_case(false, true);
}

static void test_fat32_both_marks(void)
{
    fat32_case(true, true);
}

// While the computer has the card nothing else may mount or use it.
static void test_card_is_not_mounted_while_owned(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, __wrap_aka_sd_mount());
    TEST_ASSERT_TRUE(__wrap_aka_sd_is_mounted());
    owned = true;
    TEST_ASSERT_EQUAL_INT(ESP_OK, __wrap_aka_sd_mount());
    TEST_ASSERT_FALSE(__wrap_aka_sd_is_mounted());
    TEST_ASSERT_EQUAL_INT(1, real_mounts);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_clean_images_are_not_written);
    RUN_TEST(test_exfat_volume_dirty_is_cleared);
    RUN_TEST(test_fat32_boot_sector_mark);
    RUN_TEST(test_fat32_fat_mark);
    RUN_TEST(test_fat32_both_marks);
    RUN_TEST(test_card_is_not_mounted_while_owned);
    return UNITY_END();
}
