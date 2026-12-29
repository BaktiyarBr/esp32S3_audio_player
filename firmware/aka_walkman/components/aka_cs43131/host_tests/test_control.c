// Volume, mute, gain and the DoP switch.
#include <math.h>
#include <string.h>

#include "aka_cs43131_priv.h"
#include "fake_dac.h"
#include "host_log.h"
#include "unity.h"

void setUp(void)
{
    aka_cs43131_power_down();
    fake_reset(fake_default_setup());
    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_init());
    aka_host_log_reset();
}

void tearDown(void)
{
    TEST_ASSERT_TRUE(fake_hv_never_set());
}

static void assert_volume(float db, int steps)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_volume_db(db));
    TEST_ASSERT_EQUAL(steps, fake_register(CS_REG_PCM_VOL_A));
    TEST_ASSERT_EQUAL(steps, fake_register(CS_REG_PCM_VOL_B));
    TEST_ASSERT_EQUAL(steps, fake_register(CS_REG_DSD_VOL_A));
    TEST_ASSERT_EQUAL(steps, fake_register(CS_REG_DSD_VOL_B));
}

static void test_volume_is_in_half_db_steps(void)
{
    assert_volume(0.0f, 0);
    assert_volume(-20.0f, 40);
    assert_volume(-30.5f, 61);
    assert_volume(-80.0f, 160);
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "clamped"));
}

static void test_volume_outside_the_range_is_clamped_with_a_warning(void)
{
    assert_volume(-200.0f, 160);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "W cs43131: volume -200.0 dB clamped"));
    assert_volume(12.0f, 0);
}

static void test_volume_must_be_a_number(void)
{
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_cs43131_set_volume_db(NAN));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_cs43131_set_volume_db(INFINITY));
    TEST_ASSERT_EQUAL(60, fake_register(CS_REG_PCM_VOL_A));
}

static void test_mute_sets_the_documented_bits(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_mute(true));
    TEST_ASSERT_EQUAL_HEX8(0xEF, fake_register(CS_REG_PCM_CTL1));
    TEST_ASSERT_EQUAL_HEX8(0xEF, fake_register(CS_REG_DSD_CTL1));
    TEST_ASSERT_BITS_HIGH(CS_PDN_HP, fake_register(CS_REG_PDN));

    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_mute(false));
    TEST_ASSERT_EQUAL_HEX8(0xEC, fake_register(CS_REG_PCM_CTL1));
    TEST_ASSERT_EQUAL_HEX8(0xEC, fake_register(CS_REG_DSD_CTL1));
    TEST_ASSERT_BITS_LOW(CS_PDN_HP, fake_register(CS_REG_PDN));
}

static void test_gain_profiles_select_out_fs(void)
{
    const struct {
        aka_cs43131_gain_t profile;
        uint8_t value;
    } cases[] = {
        {AKA_CS43131_GAIN_LOW, 0x00},
        {AKA_CS43131_GAIN_MID, 0x10},
        {AKA_CS43131_GAIN_HIGH, 0x20},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_gain(cases[i].profile));
        TEST_ASSERT_EQUAL_HEX8(cases[i].value, fake_register(CS_REG_HP_OUTPUT));
    }
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_cs43131_set_gain((aka_cs43131_gain_t)3));
}

static void test_gain_changes_with_the_amplifier_off(void)
{
    aka_cs43131_set_format(48000, 24);
    int start = fake_event_count();

    aka_cs43131_set_gain(AKA_CS43131_GAIN_LOW);

    int gain = fake_find_write(CS_REG_HP_OUTPUT, 0x00, start);
    bool off = false;
    for (int i = start; i < gain; i++) {
        off = off || (fake_event(i).reg == CS_REG_PDN && (fake_event(i).value & CS_PDN_HP));
    }
    TEST_ASSERT_TRUE(off);
    TEST_ASSERT_BITS_LOW(CS_PDN_HP, fake_register(CS_REG_PDN));
}

// Mute before the switch, unmute after it.
static void assert_switch_is_muted(int start, uint8_t dsd_control)
{
    int mute = fake_find_write(CS_REG_PCM_CTL1, 0xEF, start);
    int change = fake_find_write(CS_REG_DSD_CTL2, dsd_control, start);
    int unmute = fake_find_write(CS_REG_PCM_CTL1, 0xEC, change);
    TEST_ASSERT_TRUE(mute >= 0 && change > mute && unmute > change);
}

static void test_dop_switches_while_muted(void)
{
    aka_cs43131_set_format(176400, 24);
    int start = fake_event_count();

    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_dop(true));
    assert_switch_is_muted(start, 0x50);

    start = fake_event_count();
    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_dop(false));
    assert_switch_is_muted(start, 0x02);
}

// The volume of both modes is on the DAC before a switch lets any sound out.
static void assert_volume_written_before_unmute(int start, uint8_t steps)
{
    int unmute = fake_find_write(CS_REG_DSD_CTL1, 0xEC, start);
    const uint32_t registers[] = {CS_REG_PCM_VOL_A, CS_REG_PCM_VOL_B, CS_REG_DSD_VOL_A,
                                  CS_REG_DSD_VOL_B};
    for (size_t i = 0; i < sizeof(registers) / sizeof(registers[0]); i++) {
        int written = fake_find_write(registers[i], steps, start);
        TEST_ASSERT_TRUE(written >= 0 && written < unmute);
    }
}

static void test_dop_switches_write_the_current_volume_before_unmuting(void)
{
    aka_cs43131_set_format(176400, 24);
    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_volume_db(-50.0f));
    int start = fake_event_count();

    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_dop(true));
    assert_volume_written_before_unmute(start, 100);

    assert_volume(-62.0f, 124); // a change during DSD reaches its registers
    start = fake_event_count();
    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_dop(false));
    assert_volume_written_before_unmute(start, 124);
}

static void test_dop_stays_muted_if_the_volume_cannot_be_written(void)
{
    aka_cs43131_set_format(176400, 24);
    aka_cs43131_set_volume_db(-50.0f);
    fake_fail_write(CS_REG_DSD_VOL_A, 100);

    TEST_ASSERT_EQUAL(ESP_FAIL, aka_cs43131_set_dop(true));

    TEST_ASSERT_EQUAL_HEX8(0xEF, fake_register(CS_REG_PCM_CTL1));
    TEST_ASSERT_EQUAL_HEX8(0xEF, fake_register(CS_REG_DSD_CTL1));
    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_dop(true));
    TEST_ASSERT_EQUAL_HEX8(0xEC, fake_register(CS_REG_DSD_CTL1));
}

static void test_dop_keeps_the_users_mute(void)
{
    aka_cs43131_mute(true);

    aka_cs43131_set_dop(true);

    TEST_ASSERT_EQUAL_HEX8(0xEF, fake_register(CS_REG_PCM_CTL1));
}

static void test_dsd_speed_follows_the_format(void)
{
    aka_cs43131_set_dop(true);
    aka_cs43131_set_format(352800, 24);
    TEST_ASSERT_EQUAL_HEX8(0x54, fake_register(CS_REG_DSD_CTL2));

    aka_cs43131_set_format(176400, 24);
    TEST_ASSERT_EQUAL_HEX8(0x50, fake_register(CS_REG_DSD_CTL2));
}

static void assert_amplifier_is_on(void)
{
    TEST_ASSERT_BITS_LOW(CS_PDN_HP | CS_PDN_ASP, fake_register(CS_REG_PDN));
}

static void test_lost_power_down_report_does_not_block_later_changes(void)
{
    aka_cs43131_set_format(48000, 24);
    fake_setup_t setup = fake_default_setup();
    setup.pdn_done_lost = true;
    fake_change_setup(setup);
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, aka_cs43131_set_gain(AKA_CS43131_GAIN_LOW));
    fake_change_setup(fake_default_setup());

    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_gain(AKA_CS43131_GAIN_LOW));

    TEST_ASSERT_EQUAL_HEX8(0x00, fake_register(CS_REG_HP_OUTPUT));
    assert_amplifier_is_on();
}

// The power-up fails once, before (PAD_CFG) or after (POP_FREE_1) the amplifier.
static void test_same_format_repeats_a_failed_power_up(void)
{
    const cs43131_reg_t steps[] = {{CS_REG_PAD_CFG, 0x02}, {CS_REG_POP_FREE_1, 0x00}};
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        aka_cs43131_power_down();
        aka_cs43131_init();
        fake_fail_write(steps[i].reg, steps[i].value);
        TEST_ASSERT_EQUAL(ESP_FAIL, aka_cs43131_set_format(48000, 24));

        TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_format(48000, 24));

        assert_amplifier_is_on();
        TEST_ASSERT_EQUAL_HEX8(0x00, fake_register(CS_REG_POP_FREE_1));
    }
}

static void test_unmute_repeats_a_failed_power_up(void)
{
    fake_fail_write(CS_REG_POP_FREE_1, 0x00);
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_cs43131_mute(false));

    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_mute(false));

    assert_amplifier_is_on();
    TEST_ASSERT_EQUAL_HEX8(0x00, fake_register(CS_REG_POP_FREE_1));
}

static void test_same_gain_repeats_a_failed_power_up(void)
{
    aka_cs43131_set_format(48000, 24);
    fake_fail_write(CS_REG_POP_FREE_1, 0x00);
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_cs43131_set_gain(AKA_CS43131_GAIN_LOW));

    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_gain(AKA_CS43131_GAIN_LOW));

    assert_amplifier_is_on();
    TEST_ASSERT_EQUAL_HEX8(0x00, fake_register(CS_REG_POP_FREE_1));
}

static void test_failed_dop_switch_is_repeated(void)
{
    aka_cs43131_set_format(176400, 24);
    fake_fail_write(CS_REG_DSD_CTL2, 0x50);
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_cs43131_set_dop(true));
    TEST_ASSERT_EQUAL_HEX8(0xEF, fake_register(CS_REG_PCM_CTL1));

    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_dop(true));

    TEST_ASSERT_EQUAL_HEX8(0x50, fake_register(CS_REG_DSD_CTL2));
    // The mute after the failure was the driver's, not the user's.
    TEST_ASSERT_EQUAL_HEX8(0xEC, fake_register(CS_REG_PCM_CTL1));
    assert_amplifier_is_on();
}

static void test_repeated_gain_change_brings_the_amplifier_back(void)
{
    aka_cs43131_set_format(48000, 24);
    fake_fail_write(CS_REG_HP_OUTPUT, 0x00);
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_cs43131_set_gain(AKA_CS43131_GAIN_LOW));

    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_gain(AKA_CS43131_GAIN_LOW));

    TEST_ASSERT_EQUAL_HEX8(0x00, fake_register(CS_REG_HP_OUTPUT));
    assert_amplifier_is_on();
}

static void test_changes_before_any_sound_leave_the_amplifier_off(void)
{
    aka_cs43131_set_gain(AKA_CS43131_GAIN_LOW);
    aka_cs43131_set_dop(true);

    TEST_ASSERT_BITS_HIGH(CS_PDN_HP, fake_register(CS_REG_PDN));
}

static void test_controls_need_the_dac_on(void)
{
    bool present = false;
    aka_cs43131_power_down();

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_cs43131_set_volume_db(-20));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_cs43131_mute(false));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_cs43131_set_gain(AKA_CS43131_GAIN_LOW));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_cs43131_set_dop(true));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_cs43131_hp_present(&present));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_volume_is_in_half_db_steps);
    RUN_TEST(test_volume_outside_the_range_is_clamped_with_a_warning);
    RUN_TEST(test_volume_must_be_a_number);
    RUN_TEST(test_mute_sets_the_documented_bits);
    RUN_TEST(test_gain_profiles_select_out_fs);
    RUN_TEST(test_gain_changes_with_the_amplifier_off);
    RUN_TEST(test_dop_switches_while_muted);
    RUN_TEST(test_dop_switches_write_the_current_volume_before_unmuting);
    RUN_TEST(test_dop_stays_muted_if_the_volume_cannot_be_written);
    RUN_TEST(test_dop_keeps_the_users_mute);
    RUN_TEST(test_dsd_speed_follows_the_format);
    RUN_TEST(test_lost_power_down_report_does_not_block_later_changes);
    RUN_TEST(test_same_format_repeats_a_failed_power_up);
    RUN_TEST(test_unmute_repeats_a_failed_power_up);
    RUN_TEST(test_same_gain_repeats_a_failed_power_up);
    RUN_TEST(test_failed_dop_switch_is_repeated);
    RUN_TEST(test_repeated_gain_change_brings_the_amplifier_back);
    RUN_TEST(test_changes_before_any_sound_leave_the_amplifier_off);
    RUN_TEST(test_controls_need_the_dac_on);
    return UNITY_END();
}
