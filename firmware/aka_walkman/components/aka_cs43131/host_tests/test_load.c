// Headphone detect and the DC load measurement.
#include <string.h>

#include "aka_cs43131_priv.h"
#include "fake_dac.h"
#include "host_log.h"
#include "unity.h"

static fake_setup_t setup;

void setUp(void)
{
    aka_cs43131_power_down();
    setup = fake_default_setup();
    fake_reset(setup);
    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_init());
}

void tearDown(void)
{
    TEST_ASSERT_TRUE(fake_hv_never_set());
    // Off after every case.
    TEST_ASSERT_BITS_LOW(0x80, fake_register(CS_REG_HPLOAD));
}

static esp_err_t measure(float *ohm)
{
    fake_change_setup(setup);
    return aka_cs43131_measure_load(ohm);
}

static bool present_for(uint8_t status)
{
    bool present = false;
    setup.hp_status = status;
    fake_change_setup(setup);
    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_hp_present(&present));
    return present;
}

static void test_detect_is_set_up_with_the_inverted_pin(void)
{
    TEST_ASSERT_TRUE(fake_find_write(CS_REG_HP_DETECT, 0xEA, 0) >= 0);
}

static void test_detect_is_set_up_after_every_init(void)
{
    aka_cs43131_power_down();
    int start = fake_event_count();

    aka_cs43131_init();

    TEST_ASSERT_TRUE(fake_find_write(CS_REG_HP_DETECT, 0xEA, start) >= 0);
}

static void test_only_the_plug_bit_alone_means_plugged(void)
{
    TEST_ASSERT_TRUE(present_for(0x40));
    TEST_ASSERT_FALSE(present_for(0x20));
    TEST_ASSERT_FALSE(present_for(0x00));
    TEST_ASSERT_FALSE(present_for(0x60));
}

static void test_load_is_the_lower_channel(void)
{
    float ohm = 0;

    TEST_ASSERT_EQUAL(ESP_OK, measure(&ohm));

    TEST_ASSERT_EQUAL_FLOAT(31.0f, ohm);
    // Both channels, one after the other.
    TEST_ASSERT_TRUE(fake_find_write(CS_REG_HPLOAD, 0x81, 0) >= 0);
    TEST_ASSERT_TRUE(fake_find_write(CS_REG_HPLOAD, 0x91, 0) >= 0);
}

static void test_both_values_are_reported_with_fractions(void)
{
    float ohm[2] = {0};
    setup.ohm_a = 22.5f;
    setup.ohm_b = 600.125f;
    fake_change_setup(setup);

    TEST_ASSERT_EQUAL(ESP_OK, cs43131_measure_channels(ohm));

    TEST_ASSERT_EQUAL_FLOAT(22.5f, ohm[0]);
    TEST_ASSERT_EQUAL_FLOAT(600.125f, ohm[1]);
}

static void test_playing_is_refused(void)
{
    float ohm = 0;
    aka_cs43131_set_format(48000, 24);
    int start = fake_event_count();

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, measure(&ohm));

    TEST_ASSERT_EQUAL(-1, fake_find_register(CS_REG_HPLOAD, start));
}

static void test_paused_audio_is_measured_with_the_amplifier_off(void)
{
    float ohm = 0;
    aka_cs43131_set_format(48000, 24);
    aka_cs43131_mute(true);
    int start = fake_event_count();

    TEST_ASSERT_EQUAL(ESP_OK, measure(&ohm));

    int enable = fake_find_write(CS_REG_HPLOAD, 0x80, start);
    bool off = false;
    for (int i = start; i < enable; i++) {
        off = off || (fake_event(i).reg == CS_REG_PDN && (fake_event(i).value & CS_PDN_HP));
    }
    TEST_ASSERT_TRUE(off);
    // Back as it was: amplifier on and muted.
    TEST_ASSERT_BITS_LOW(CS_PDN_HP, fake_register(CS_REG_PDN));
    TEST_ASSERT_EQUAL_HEX8(0xEF, fake_register(CS_REG_PCM_CTL1));
}

static void test_empty_jack_is_not_found(void)
{
    float ohm = 0;
    setup.hp_status = 0x20;

    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, measure(&ohm));
}

static void test_unplug_during_the_measurement_is_not_found(void)
{
    float ohm = 0;
    setup.load_error = 0x40;

    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, measure(&ohm));
}

static void test_out_of_range_flag_is_an_invalid_response(void)
{
    float ohm = 0;
    setup.load_error = 0x10;

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_RESPONSE, measure(&ohm));
}

static void test_amplifier_on_flag_is_an_invalid_state(void)
{
    float ohm = 0;
    setup.load_error = 0x20;

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, measure(&ohm));
}

static void test_low_values_without_a_flag_are_rejected(void)
{
    float ohm = 0;
    setup.ohm_a = 0.5f;
    setup.ohm_b = 5.0f;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_RESPONSE, measure(&ohm));

    setup.ohm_a = 33.0f;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_RESPONSE, measure(&ohm));
}

static void test_the_range_is_8_to_1200_ohm(void)
{
    float ohm = 0;
    setup.ohm_a = 8.0f;
    setup.ohm_b = 1200.0f;
    TEST_ASSERT_EQUAL(ESP_OK, measure(&ohm));

    setup.ohm_b = 1200.125f;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_RESPONSE, measure(&ohm));
}

static void test_a_broken_transfer_is_logged(void)
{
    float ohm = 0;
    fake_fail_write(CS_REG_INT_MASK_4, 0x00);
    aka_host_log_reset();

    TEST_ASSERT_EQUAL(ESP_FAIL, measure(&ohm));

    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "W cs43131: load measurement rc="));
}

static void test_dac_off_is_an_invalid_state(void)
{
    float ohm = 0;
    aka_cs43131_power_down();

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, measure(&ohm));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_detect_is_set_up_with_the_inverted_pin);
    RUN_TEST(test_detect_is_set_up_after_every_init);
    RUN_TEST(test_only_the_plug_bit_alone_means_plugged);
    RUN_TEST(test_load_is_the_lower_channel);
    RUN_TEST(test_both_values_are_reported_with_fractions);
    RUN_TEST(test_playing_is_refused);
    RUN_TEST(test_paused_audio_is_measured_with_the_amplifier_off);
    RUN_TEST(test_empty_jack_is_not_found);
    RUN_TEST(test_unplug_during_the_measurement_is_not_found);
    RUN_TEST(test_out_of_range_flag_is_an_invalid_response);
    RUN_TEST(test_amplifier_on_flag_is_an_invalid_state);
    RUN_TEST(test_low_values_without_a_flag_are_rejected);
    RUN_TEST(test_the_range_is_8_to_1200_ohm);
    RUN_TEST(test_a_broken_transfer_is_logged);
    RUN_TEST(test_dac_off_is_an_invalid_state);
    return UNITY_END();
}
