// Mount, probe, removal and unmount, against a fake card.
#include <string.h>

#include "aka_sd.h"
#include "aka_sd_priv.h"
#include "esp_event.h"
#include "fake_port.h"
#include "host_log.h"
#include "unity.h"

static int times_logged(const char *text)
{
    int count = 0;
    for (const char *at = aka_host_log_text(); (at = strstr(at, text)) != NULL; at++) {
        count++;
    }
    return count;
}

static void poll_times(int times)
{
    for (int i = 0; i < times; i++) {
        aka_sd_poll();
    }
}

void setUp(void)
{
    fake_port_reset();
    (void)aka_sd_unmount(); // back to "not mounted, not wanted"
    fake_port_reset();
    fake_events_reset();
    aka_host_log_reset();
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL_INT(0, fake_calls.locked);
    TEST_ASSERT_EQUAL_INT(0, fake_calls.quiet);
}

static void test_mount_log_and_event(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_sd_mount());

    TEST_ASSERT_TRUE(aka_sd_is_mounted());
    TEST_ASSERT_EQUAL_STRING("4@40000 ", fake_calls.opens);
    TEST_ASSERT_EQUAL_INT(1, times_logged("sd: mounted fs=FAT size_mb=30436 bus=4bit khz=40000"));
    TEST_ASSERT_EQUAL_INT(1, fake_event_count(AKA_EVENT_SD_MOUNTED));
}

static void test_exfat_is_named(void)
{
    fake_card.exfat = true;

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_sd_mount());

    TEST_ASSERT_EQUAL_INT(1, times_logged("sd: mounted fs=exFAT "));
}

static void test_no_card_is_logged_once(void)
{
    fake_card.inserted = false;

    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_sd_mount());
    poll_times(3);

    TEST_ASSERT_FALSE(aka_sd_is_mounted());
    TEST_ASSERT_EQUAL_INT(1, times_logged("sd: no card"));
    TEST_ASSERT_EQUAL_INT(0, fake_event_count(AKA_EVENT_SD_ERROR));
}

static void test_card_inserted_later_is_mounted(void)
{
    fake_card.inserted = false;
    (void)aka_sd_mount();

    fake_card.inserted = true;
    poll_times(1);

    TEST_ASSERT_TRUE(aka_sd_is_mounted());
    TEST_ASSERT_EQUAL_INT(1, fake_event_count(AKA_EVENT_SD_MOUNTED));
}

static void test_removal_and_reinsertion(void)
{
    (void)aka_sd_mount();

    fake_card.inserted = false;
    poll_times(3);

    TEST_ASSERT_FALSE(aka_sd_is_mounted());
    TEST_ASSERT_EQUAL_INT(1, times_logged("sd: card removed"));
    TEST_ASSERT_EQUAL_INT(0, times_logged("sd: no card"));
    TEST_ASSERT_EQUAL_INT(1, fake_event_count(AKA_EVENT_SD_REMOVED));
    TEST_ASSERT_EQUAL_INT(1, fake_calls.closes);

    fake_card.inserted = true;
    poll_times(1);

    TEST_ASSERT_TRUE(aka_sd_is_mounted());
    TEST_ASSERT_EQUAL_INT(2, fake_event_count(AKA_EVENT_SD_MOUNTED));
}

static void test_falls_back_to_one_bit(void)
{
    fake_card.four_bit_broken = true;

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_sd_mount());

    TEST_ASSERT_EQUAL_STRING("4@40000 1@40000 ", fake_calls.opens);
    TEST_ASSERT_EQUAL_INT(1, times_logged(" bus=1bit "));
}

static void test_crc_errors_step_the_clock_down(void)
{
    fake_card.max_clean_khz = 10000;

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_sd_mount());

    TEST_ASSERT_EQUAL_STRING("4@40000 4@20000 4@10000 ", fake_calls.opens);
    TEST_ASSERT_EQUAL_INT(1, times_logged(" khz=10000"));
}

static void test_unsupported_fs_is_not_mounted(void)
{
    fake_card.fs_result = ESP_ERR_NOT_SUPPORTED;

    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, aka_sd_mount());
    poll_times(3);

    TEST_ASSERT_FALSE(aka_sd_is_mounted());
    TEST_ASSERT_EQUAL_INT(1, times_logged("sd: unsupported fs"));
    TEST_ASSERT_EQUAL_INT(1, fake_event_count(AKA_EVENT_SD_ERROR));
    TEST_ASSERT_EQUAL_INT(1, fake_calls.closes); // not tried again while it stays in
}

static void test_card_swapped_after_unsupported_one_is_mounted(void)
{
    fake_card.fs_result = ESP_ERR_NOT_SUPPORTED;
    (void)aka_sd_mount();

    fake_card.inserted = false;
    poll_times(1);
    fake_card.inserted = true;
    fake_card.fs_result = ESP_OK;
    poll_times(1);

    TEST_ASSERT_TRUE(aka_sd_is_mounted());
}

static void test_damaged_card_is_given_up_until_pulled(void)
{
    fake_card.fs_result = ESP_FAIL;
    (void)aka_sd_mount();

    poll_times(10);
    TEST_ASSERT_EQUAL_INT(4, fake_calls.closes); // the mount and 3 probes

    fake_card.inserted = false;
    poll_times(1);
    fake_card.inserted = true;
    fake_card.fs_result = ESP_OK;
    poll_times(1);

    TEST_ASSERT_TRUE(aka_sd_is_mounted());
}

static void test_card_whose_init_times_out_is_given_up(void)
{
    fake_card.init_times_out = true;
    (void)aka_sd_mount();

    poll_times(10);

    // The mount and 3 probes, each 4-bit then 1-bit.
    TEST_ASSERT_EQUAL_STRING("4@40000 1@40000 4@40000 1@40000 "
                             "4@40000 1@40000 4@40000 1@40000 ",
                             fake_calls.opens);
    TEST_ASSERT_EQUAL_INT(1, times_logged("sd: no card"));
}

static void test_unmount_flushes_and_stays_unmounted(void)
{
    (void)aka_sd_mount();

    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_sd_unmount());
    poll_times(2);

    TEST_ASSERT_FALSE(aka_sd_is_mounted());
    TEST_ASSERT_EQUAL_INT(1, fake_calls.flushes);
    TEST_ASSERT_EQUAL_INT(1, fake_calls.closes);
    TEST_ASSERT_EQUAL_INT(1, times_logged("sd: mounted"));
    TEST_ASSERT_EQUAL_INT(0, fake_event_count(AKA_EVENT_SD_REMOVED));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_mount_log_and_event);
    RUN_TEST(test_exfat_is_named);
    RUN_TEST(test_no_card_is_logged_once);
    RUN_TEST(test_card_inserted_later_is_mounted);
    RUN_TEST(test_removal_and_reinsertion);
    RUN_TEST(test_falls_back_to_one_bit);
    RUN_TEST(test_crc_errors_step_the_clock_down);
    RUN_TEST(test_unsupported_fs_is_not_mounted);
    RUN_TEST(test_card_swapped_after_unsupported_one_is_mounted);
    RUN_TEST(test_damaged_card_is_given_up_until_pulled);
    RUN_TEST(test_card_whose_init_times_out_is_given_up);
    RUN_TEST(test_unmount_flushes_and_stays_unmounted);
    return UNITY_END();
}
