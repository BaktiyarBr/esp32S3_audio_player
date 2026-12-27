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
    const aka_otadata_changes_t changes = aka_otadata_activate(&data, 1, 0);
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
        data = apply(data, aka_otadata_activate(&data, slot, 1 - slot));
        TEST_ASSERT_EQUAL_INT(slot, bootloader(&data));
        data = apply(data, aka_otadata_begin_trial(&data, slot));
        data = apply(data, aka_otadata_confirm(&data, slot));
        TEST_ASSERT_EQUAL_INT(slot, bootloader(&data));
    }
}

static void confirmed_image_stays(void)
{
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 1, 0));
    data = apply(data, aka_otadata_begin_trial(&data, 1));
    data = apply(data, aka_otadata_confirm(&data, 1));
    TEST_ASSERT_EQUAL_INT(1, bootloader(&data));
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_take_rollback(&data, 1).count);
}

static void reset_during_trial_rolls_back_and_says_so_once(void)
{
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 1, 0));
    data = apply(data, aka_otadata_begin_trial(&data, 1));
    // Crash: the next boot.
    TEST_ASSERT_EQUAL_INT(0, bootloader(&data));
    const aka_otadata_changes_t rollback = aka_otadata_take_rollback(&data, 0);
    TEST_ASSERT_EQUAL_INT(1, rollback.count);
    data = apply(data, rollback);
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_take_rollback(&data, 0).count);
    TEST_ASSERT_EQUAL_INT(0, bootloader(&data));
    // The next update goes to the slot that failed.
    data = apply(data, aka_otadata_activate(&data, 1, 0));
    TEST_ASSERT_EQUAL_INT(1, bootloader(&data));
}

static void image_that_never_started_counts_as_rollback(void)
{
    // The new slot is corrupt: the bootloader falls back, the entry stays NEW.
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 1, 0));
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
    data = apply(data, aka_otadata_activate(&data, 1, 0));
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_begin_trial(&data, 0).count);
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_begin_trial(&data, AKA_OTA_SLOT_NONE).count);
}

static void a_bootloader_with_rollback_is_handled_too(void)
{
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 1, 0));
    data.entry[1].state = AKA_OTA_STATE_PENDING;
    TEST_ASSERT_EQUAL_INT(1, aka_otadata_begin_trial(&data, 1).count);
}

static void recovery_is_entered_once(void)
{
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 1, 0));
    data = apply(data, aka_otadata_begin_trial(&data, 1));
    data = apply(data, aka_otadata_confirm(&data, 1));

    const aka_otadata_changes_t aside = aka_otadata_set_aside(&data, 1);
    TEST_ASSERT_EQUAL_INT(2, aside.count);
    TEST_ASSERT_EQUAL_INT(0, aside.index[0]); // not the running image's sector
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
    data = apply(data, aka_otadata_activate(&data, 1, 0));
    data = apply(data, aka_otadata_begin_trial(&data, 1));
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_restore(&data).count);
    data = apply(data, aka_otadata_take_rollback(&data, 0));
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_restore(&data).count);
}

// otadata selects ota_1, which cannot be loaded, so ota_0 runs. The update
// goes to ota_1 and ota_0 stays the way back.
static void update_while_the_selected_slot_is_broken(void)
{
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 1, 0));
    data = apply(data, aka_otadata_begin_trial(&data, 1));
    data = apply(data, aka_otadata_confirm(&data, 1));
    TEST_ASSERT_EQUAL_INT(1, bootloader(&data)); // selected, but running is 0

    data = apply(data, aka_otadata_activate(&data, 1, 0));
    TEST_ASSERT_EQUAL_INT(1, bootloader(&data));
    data = apply(data, aka_otadata_begin_trial(&data, 1));
    TEST_ASSERT_EQUAL_INT(0, bootloader(&data)); // not the new image again
}

// Nothing selects the running slot: it is recorded before the switch.
static void the_way_back_is_recorded_first(void)
{
    aka_otadata_t data = blank();
    data.entry[0] = serial_flashed().entry[0];
    data.entry[0].seq = 2; // ota_1, broken; ota_0 runs
    data.entry[0].crc = aka_otadata_crc(2);
    const aka_otadata_changes_t changes = aka_otadata_activate(&data, 1, 0);
    TEST_ASSERT_EQUAL_INT(2, changes.count);
    aka_otadata_t half = data; // power lost after the first write
    half.entry[changes.index[0]] = changes.entry[0];
    TEST_ASSERT_EQUAL_INT(0, bootloader(&half));
    data = apply(data, changes);
    TEST_ASSERT_EQUAL_INT(1, bootloader(&data));
    data = apply(data, aka_otadata_begin_trial(&data, 1));
    TEST_ASSERT_EQUAL_INT(0, bootloader(&data));
}

// No slot can be loaded: a trial that fails ends in recovery, never in the
// same image off trial.
static void with_no_way_back_a_failed_trial_ends_in_recovery(void)
{
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 0, AKA_OTA_SLOT_NONE));
    data = apply(data, aka_otadata_begin_trial(&data, 0));
    TEST_ASSERT_EQUAL_INT(RECOVERY, bootloader(&data));

    // otadata selects ota_1: that entry must not bring the new image back.
    data = blank();
    data.entry[0] = serial_flashed().entry[0];
    data.entry[0].seq = 2;
    data.entry[0].crc = aka_otadata_crc(2);
    data = apply(data, aka_otadata_activate(&data, 0, AKA_OTA_SLOT_NONE));
    TEST_ASSERT_EQUAL_INT(0, bootloader(&data));
    data = apply(data, aka_otadata_begin_trial(&data, 0));
    TEST_ASSERT_EQUAL_INT(RECOVERY, bootloader(&data));

    data = blank();
    data = apply(data, aka_otadata_activate(&data, 0, AKA_OTA_SLOT_NONE));
    TEST_ASSERT_EQUAL_INT(0, bootloader(&data));
    data = apply(data, aka_otadata_begin_trial(&data, 0));
    TEST_ASSERT_EQUAL_INT(RECOVERY, bootloader(&data));
}

static void the_slot_to_keep(void)
{
    const aka_otadata_t data = serial_flashed(); // selects ota_0
    const bool both[] = {true, true};
    const bool only_1[] = {false, true};
    const bool only_0[] = {true, false};
    const bool none[] = {false, false};
    // Running: that one, whatever otadata says.
    TEST_ASSERT_EQUAL_INT(1, aka_otadata_keep_slot(&data, 1, none));
    // Recovery: never the only good image.
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_keep_slot(&data, AKA_OTA_SLOT_NONE, both));
    TEST_ASSERT_EQUAL_INT(1, aka_otadata_keep_slot(&data, AKA_OTA_SLOT_NONE, only_1));
    TEST_ASSERT_EQUAL_INT(0, aka_otadata_keep_slot(&data, AKA_OTA_SLOT_NONE, only_0));
    TEST_ASSERT_EQUAL_INT(AKA_OTA_SLOT_NONE,
                          aka_otadata_keep_slot(&data, AKA_OTA_SLOT_NONE, none));
}

// The power goes during any one of the writes into or out of recovery: the
// sector it hit is blank. After at most one more start the same image runs.
static void cut_anywhere_around_recovery(const aka_otadata_t *start, int running)
{
    const aka_otadata_changes_t aside = aka_otadata_set_aside(start, running);
    TEST_ASSERT_EQUAL_INT(2, aside.count);
    const aka_otadata_t data = apply(*start, aside);
    TEST_ASSERT_EQUAL_INT(RECOVERY, bootloader(&data));
    const aka_otadata_changes_t back = aka_otadata_restore(&data);
    TEST_ASSERT_EQUAL_INT(2, back.count);
    const aka_otadata_t done = apply(data, back);
    TEST_ASSERT_EQUAL_INT(running, bootloader(&done));
    const struct {
        const aka_otadata_t *from;
        const aka_otadata_changes_t *changes;
    } steps[] = {{start, &aside}, {&data, &back}};
    for (int step = 0; step < 2; step++) {
        for (int write = 0; write < steps[step].changes->count; write++) {
            aka_otadata_t cut = *steps[step].from;
            for (int i = 0; i < write; i++) {
                cut.entry[steps[step].changes->index[i]] = steps[step].changes->entry[i];
            }
            memset(&cut.entry[steps[step].changes->index[write]], 0xFF, sizeof(cut.entry[0]));
            cut = apply(cut, aka_otadata_restore(&cut)); // the next start
            TEST_ASSERT_EQUAL_INT(running, bootloader(&cut));
        }
    }
}

// A serial-flashed board has one entry.
static void a_single_entry_survives_power_cuts_around_recovery(void)
{
    const aka_otadata_t start = serial_flashed();
    cut_anywhere_around_recovery(&start, 0);
}

// Two entries, the older one for a slot that no longer loads: the running
// image must not depend on it.
static void the_running_image_survives_power_cuts_around_recovery(void)
{
    aka_otadata_t data = serial_flashed();
    data = apply(data, aka_otadata_activate(&data, 1, 0));
    data = apply(data, aka_otadata_begin_trial(&data, 1));
    data = apply(data, aka_otadata_confirm(&data, 1));
    cut_anywhere_around_recovery(&data, 1);
    cut_anywhere_around_recovery(&data, 0); // the bootloader passed over ota_1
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
    RUN_TEST(update_while_the_selected_slot_is_broken);
    RUN_TEST(the_way_back_is_recorded_first);
    RUN_TEST(with_no_way_back_a_failed_trial_ends_in_recovery);
    RUN_TEST(the_slot_to_keep);
    RUN_TEST(a_single_entry_survives_power_cuts_around_recovery);
    RUN_TEST(the_running_image_survives_power_cuts_around_recovery);
    RUN_TEST(boot_decision);
    RUN_TEST(only_a_clear_mx1_reading_counts);
    return UNITY_END();
}
