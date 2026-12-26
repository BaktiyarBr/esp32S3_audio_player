// The otadata state machine and the boot decision. bootloader() below is what
// the stock bootloader does with the entries.
#include <string.h>

#include "aka_ota_slots.h"
#include "unity.h"

#define ERASED 0xFFFFFFFFu
#define RECOVERY (-1)

void setUp(void) {}
void tearDown(void) {}

static aka_otadata_t blank(void)
{
    aka_otadata_t data;
    memset(&data, 0xFF, sizeof(data));
    return data;
}

// What tools/make_otadata.py writes on every serial flash: ota_0, never on trial.
static aka_otadata_t serial_flashed(void)
{
    aka_otadata_t data = blank();
    data.entry[0].seq = 1;
    data.entry[0].state = AKA_OTA_STATE_UNDEFINED;
    data.entry[0].crc = aka_otadata_crc(1);
    return data;
}

// Both slots hold good images.
static int bootloader(const aka_otadata_t *data)
{
    return aka_otadata_boot_slot(data);
}

static aka_otadata_t apply(aka_otadata_t data, aka_otadata_changes_t changes)
{
    return aka_otadata_apply(data, &changes);
}

static void crc_is_the_bootloaders(void)
{
    // binascii.crc32(struct.pack("<I", 1), 0xFFFFFFFF), as make_otadata.py.
    TEST_ASSERT_EQUAL_HEX32(0x4743989Au, aka_otadata_crc(1));
}

static void install_switches_slot_on_trial(void)
{
    aka_otadata_t data = serial_flashed();
    const aka_otadata_changes_t changes = aka_otadata_activate(&data, 1);
    TEST_ASSERT_EQUAL_INT(1, changes.count);
    TEST_ASSERT_EQUAL_INT(1, changes.index[0]); // the entry in use is kept
    TEST_ASSERT_EQUAL_HEX32(AKA_OTA_STATE_NEW, changes.entry[0].state);
    data = apply(data, changes);
    TEST_ASSERT_EQUAL_INT(1, bootloader(&data));
}

static void install_alternates_the_sequence(void)
{
    aka_otadata_t data = serial_flashed();
    for (int round = 0; round < 6; round++) {
        const int slot = 1 - bootloader(&data);
        data = apply(data, aka_otadata_activate(&data, slot));
        TEST_ASSERT_EQUAL_INT(slot, bootloader(&data));
        data = apply(data, aka_otadata_begin_trial(&data, slot));
        data = apply(data, aka_otadata_confirm(&data, slot));
        TEST_ASSERT_EQUAL_INT(slot, bootloader(&data));
    }
}

static void confirmed_image_stays(void)
{
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 1));
    data = apply(data, aka_otadata_begin_trial(&data, 1));
    data = apply(data, aka_otadata_confirm(&data, 1));
    TEST_ASSERT_EQUAL_INT(1, bootloader(&data));
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_take_rollback(&data, 1).count);
}

static void reset_during_trial_rolls_back_and_says_so_once(void)
{
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 1));
    data = apply(data, aka_otadata_begin_trial(&data, 1));
    // Crash: the next boot.
    TEST_ASSERT_EQUAL_INT(0, bootloader(&data));
    const aka_otadata_changes_t rollback = aka_otadata_take_rollback(&data, 0);
    TEST_ASSERT_EQUAL_INT(1, rollback.count);
    data = apply(data, rollback);
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_take_rollback(&data, 0).count);
    TEST_ASSERT_EQUAL_INT(0, bootloader(&data));
    // The next update goes to the slot that failed.
    data = apply(data, aka_otadata_activate(&data, 1));
    TEST_ASSERT_EQUAL_INT(1, bootloader(&data));
}

static void image_that_never_started_counts_as_rollback(void)
{
    // The new slot is corrupt: the bootloader falls back, the entry stays NEW.
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 1));
    TEST_ASSERT_EQUAL_INT(1, aka_otadata_take_rollback(&data, 0).count);
}

static void serial_flashed_image_is_never_on_trial(void)
{
    const aka_otadata_t data = serial_flashed();
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_begin_trial(&data, 0).count);
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_take_rollback(&data, 0).count);
    const aka_otadata_t empty = blank();
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_begin_trial(&empty, 0).count);
}

static void trial_is_only_for_the_running_slot(void)
{
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 1));
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_begin_trial(&data, 0).count);
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_begin_trial(&data, AKA_OTA_SLOT_NONE).count);
}

static void a_bootloader_with_rollback_is_handled_too(void)
{
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 1));
    data.entry[1].state = AKA_OTA_STATE_PENDING;
    TEST_ASSERT_EQUAL_INT(1, aka_otadata_begin_trial(&data, 1).count);
}

static void recovery_is_entered_once(void)
{
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 1));
    data = apply(data, aka_otadata_begin_trial(&data, 1));
    data = apply(data, aka_otadata_confirm(&data, 1));

    const aka_otadata_changes_t aside = aka_otadata_set_aside(&data);
    TEST_ASSERT_EQUAL_INT(2, aside.count);
    TEST_ASSERT_EQUAL_INT(0, aside.index[0]); // the older one first
    // Power lost after the first write: still the image that was running.
    aka_otadata_t half = data;
    half.entry[aside.index[0]] = aside.entry[0];
    TEST_ASSERT_EQUAL_INT(1, bootloader(&half));

    data = apply(data, aside);
    TEST_ASSERT_EQUAL_INT(RECOVERY, bootloader(&data));
    const aka_otadata_changes_t back = aka_otadata_restore(&data);
    TEST_ASSERT_EQUAL_INT(2, back.count);
    TEST_ASSERT_EQUAL_INT(1, back.index[0]); // the newer one first
    data = apply(data, back);
    TEST_ASSERT_EQUAL_INT(1, bootloader(&data));
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_restore(&data).count);
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_begin_trial(&data, 1).count);
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_take_rollback(&data, AKA_OTA_SLOT_NONE).count);
}

static void restore_leaves_rolled_back_entries_alone(void)
{
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 1));
    data = apply(data, aka_otadata_begin_trial(&data, 1));
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_restore(&data).count);
    data = apply(data, aka_otadata_take_rollback(&data, 0));
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_restore(&data).count);
}

// E-10: MX1 held, not held, both slots invalid.
static void boot_decision(void)
{
    TEST_ASSERT_EQUAL_INT(AKA_OTA_BOOT_RECOVERY, aka_ota_boot_decision(true, true));
    TEST_ASSERT_EQUAL_INT(AKA_OTA_BOOT_MAIN, aka_ota_boot_decision(false, true));
    TEST_ASSERT_EQUAL_INT(AKA_OTA_BOOT_RECOVERY, aka_ota_boot_decision(false, false));
    const aka_otadata_t empty = blank(); // no slot selected: the factory app
    TEST_ASSERT_EQUAL_INT(RECOVERY, bootloader(&empty));
}

static bool held(int value)
{
    const int samples[] = {value, value, value, value, value, value, value, value};
    return aka_ota_mx1_held(samples, 8);
}

static void only_a_clear_mx1_reading_counts(void)
{
    TEST_ASSERT_TRUE(held(524));  // MX1 alone
    TEST_ASSERT_FALSE(held(410)); // MX1 and MX2
    TEST_ASSERT_FALSE(held(642)); // MX2
    TEST_ASSERT_FALSE(held(1000));
    TEST_ASSERT_FALSE(held(0));
    const int bounce[] = {524, 524, 524, 1000, 524, 524, 524, 524};
    TEST_ASSERT_FALSE(aka_ota_mx1_held(bounce, 8));
    const int noisy[] = {500, 550, 500, 550, 500, 550, 500, 550};
    TEST_ASSERT_FALSE(aka_ota_mx1_held(noisy, 8));
    const int few[] = {524, 524};
    TEST_ASSERT_FALSE(aka_ota_mx1_held(few, 2));
    TEST_ASSERT_FALSE(aka_ota_mx1_held(NULL, 8));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(crc_is_the_bootloaders);
    RUN_TEST(install_switches_slot_on_trial);
    RUN_TEST(install_alternates_the_sequence);
    RUN_TEST(confirmed_image_stays);
    RUN_TEST(reset_during_trial_rolls_back_and_says_so_once);
    RUN_TEST(image_that_never_started_counts_as_rollback);
    RUN_TEST(serial_flashed_image_is_never_on_trial);
    RUN_TEST(trial_is_only_for_the_running_slot);
    RUN_TEST(a_bootloader_with_rollback_is_handled_too);
    RUN_TEST(recovery_is_entered_once);
    RUN_TEST(restore_leaves_rolled_back_entries_alone);
    RUN_TEST(boot_decision);
    RUN_TEST(only_a_clear_mx1_reading_counts);
    return UNITY_END();
}
