// Clocking for every supported format.
#include <string.h>

#include "aka_cs43131_priv.h"
#include "fake_dac.h"
#include "host_log.h"
#include "unity.h"

#define XTAL_HZ 24576000.0
#define PLL_HZ 22579200.0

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

static void assert_clocks(int rate, int bits, bool pll, int slot)
{
    char line[80];
    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_format(rate, bits));
    snprintf(line, sizeof(line), "I cs43131: format rate=%d bits=%d clk=%s", rate, bits,
             pll ? "pll" : "xtal");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(aka_host_log_text(), line), line);

    TEST_ASSERT_EQUAL_HEX8(pll ? 0x05 : 0x00, fake_register(CS_REG_CLOCKING));
    TEST_ASSERT_EQUAL(pll ? 1 : 0, fake_register(CS_REG_PLL_START));
    double mclk = pll ? PLL_HZ : XTAL_HZ;
    int n = fake_register(CS_REG_ASP_N_LSB) | (fake_register(CS_REG_ASP_N_MSB) << 8);
    int m = fake_register(CS_REG_ASP_M_LSB) | (fake_register(CS_REG_ASP_M_MSB) << 8);
    TEST_ASSERT_EQUAL(rate * 2 * slot, (int)(mclk * n / m));
    TEST_ASSERT_EQUAL(2 * slot - 1, fake_register(CS_REG_ASP_LCPR_LSB));
    TEST_ASSERT_EQUAL(slot - 1, fake_register(CS_REG_ASP_LCHI_LSB));
    // Amplifier and serial port powered, clocks driven.
    TEST_ASSERT_BITS_LOW(CS_PDN_HP | CS_PDN_ASP, fake_register(CS_REG_PDN));
    TEST_ASSERT_EQUAL_HEX8(0x02, fake_register(CS_REG_PAD_CFG));
}

static void test_48k_family_runs_from_the_crystal(void)
{
    assert_clocks(48000, 24, false, 32);
    assert_clocks(96000, 24, false, 32);
    assert_clocks(192000, 24, false, 32);
}

static void test_44k1_family_runs_from_the_pll(void)
{
    assert_clocks(44100, 16, true, 32);
    assert_clocks(88200, 32, true, 32);
    assert_clocks(176400, 24, true, 32);
    assert_clocks(352800, 24, true, 24);
}

static void test_sample_size_follows_bits(void)
{
    aka_cs43131_set_format(44100, 16);
    TEST_ASSERT_EQUAL_HEX8(0x06, fake_register(CS_REG_SPSIZE));
    TEST_ASSERT_EQUAL_HEX8(0x05, fake_register(CS_REG_ASP_CH1_SIZE));
    TEST_ASSERT_EQUAL_HEX8(0x0D, fake_register(CS_REG_ASP_CH2_SIZE));
    aka_cs43131_set_format(44100, 24);
    TEST_ASSERT_EQUAL_HEX8(0x05, fake_register(CS_REG_SPSIZE));
    TEST_ASSERT_EQUAL_HEX8(0x06, fake_register(CS_REG_ASP_CH1_SIZE));
    aka_cs43131_set_format(44100, 32);
    TEST_ASSERT_EQUAL_HEX8(0x04, fake_register(CS_REG_SPSIZE));
    TEST_ASSERT_EQUAL_HEX8(0x07, fake_register(CS_REG_ASP_CH1_SIZE));
}

static void test_only_a_fast_bit_clock_gets_the_faster_slew_rate(void)
{
    aka_cs43131_set_format(352800, 24); // 16.9344 MHz
    TEST_ASSERT_EQUAL_HEX8(0x26, fake_register(CS_REG_SCLK_SLEW));

    aka_cs43131_set_format(192000, 24); // 12.288 MHz
    TEST_ASSERT_EQUAL_HEX8(0x2A, fake_register(CS_REG_SCLK_SLEW));
}

static void test_wrong_format_keeps_the_old_one(void)
{
    const int wrong[][2] = {{12345, 16}, {48000, 20}, {352800, 16}, {352800, 32}, {384000, 24}};
    aka_cs43131_set_format(96000, 24);
    int count = fake_event_count();

    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_cs43131_set_format(wrong[i][0], wrong[i][1]));
    }

    TEST_ASSERT_EQUAL(count, fake_event_count());
    TEST_ASSERT_EQUAL(96000, cs43131_state.rate);
}

static void test_amplifier_is_off_while_the_clocks_change(void)
{
    aka_cs43131_set_format(48000, 24);
    int start = fake_event_count();

    aka_cs43131_set_format(44100, 16);

    int clocks = fake_find_register(CS_REG_CLOCKING, start);
    int off = start;
    while (off < clocks && !(fake_event(off).reg == CS_REG_PDN &&
                             (fake_event(off).value & CS_PDN_HP))) {
        off++;
    }
    TEST_ASSERT_LESS_THAN(clocks, off);
}

static void test_same_format_is_not_switched_again(void)
{
    aka_cs43131_set_format(48000, 24);
    int count = fake_event_count();

    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_format(48000, 24));

    TEST_ASSERT_EQUAL(count, fake_event_count());
}

static void test_pll_that_does_not_lock_is_never_used(void)
{
    fake_setup_t setup = fake_default_setup();
    setup.pll_fails = true;
    fake_change_setup(setup);
    int start = fake_event_count();

    TEST_ASSERT_NOT_EQUAL(ESP_OK, aka_cs43131_set_format(44100, 16));

    TEST_ASSERT_EQUAL(-1, fake_find_write(CS_REG_CLOCKING, 0x05, start));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_cs43131_mute(false));
    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_set_format(48000, 24));
}

static void test_format_needs_the_dac_on(void)
{
    aka_cs43131_power_down();

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_cs43131_set_format(48000, 24));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_48k_family_runs_from_the_crystal);
    RUN_TEST(test_44k1_family_runs_from_the_pll);
    RUN_TEST(test_sample_size_follows_bits);
    RUN_TEST(test_only_a_fast_bit_clock_gets_the_faster_slew_rate);
    RUN_TEST(test_wrong_format_keeps_the_old_one);
    RUN_TEST(test_amplifier_is_off_while_the_clocks_change);
    RUN_TEST(test_same_format_is_not_switched_again);
    RUN_TEST(test_pll_that_does_not_lock_is_never_used);
    RUN_TEST(test_format_needs_the_dac_on);
    return UNITY_END();
}
