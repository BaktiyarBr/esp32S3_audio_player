// Power-up, identification, power-down and the shutdown handler.
#include <string.h>

#include "aka_cs43131_priv.h"
#include "aka_module.h"
#include "aka_shutdown.h"
#include "fake_dac.h"
#include "host_log.h"
#include "unity.h"

void setUp(void)
{
    aka_cs43131_power_down();
    fake_reset(fake_default_setup());
    aka_host_log_reset();
}

void tearDown(void)
{
    TEST_ASSERT_TRUE(fake_hv_never_set());
}

static void assert_logged(const char *text)
{
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(aka_host_log_text(), text), text);
}

static void test_init_powers_up_in_order(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_init());

    // Reset asserted, rail on, reset released.
    TEST_ASSERT_EQUAL(FAKE_RESET, fake_event(0).kind);
    TEST_ASSERT_EQUAL(1, fake_event(0).value);
    TEST_ASSERT_EQUAL(FAKE_RAIL, fake_event(1).kind);
    TEST_ASSERT_EQUAL(1, fake_event(1).value);
    TEST_ASSERT_EQUAL(FAKE_RESET, fake_event(2).kind);
    TEST_ASSERT_EQUAL(0, fake_event(2).value);
    assert_logged("I cs43131: id=0x43131 rev=B1");
}

static void test_init_configures_quiet_defaults(void)
{
    aka_cs43131_init();

    TEST_ASSERT_EQUAL_HEX8(0x1C, fake_register(CS_REG_CLASS_H));
    TEST_ASSERT_EQUAL_HEX8(0x20, fake_register(CS_REG_HP_OUTPUT));
    TEST_ASSERT_EQUAL_HEX8(60, fake_register(CS_REG_PCM_VOL_A)); // -30 dB
    TEST_ASSERT_EQUAL_HEX8(60, fake_register(CS_REG_PCM_VOL_B));
    TEST_ASSERT_EQUAL_HEX8(0xEC, fake_register(CS_REG_PCM_CTL1));
    TEST_ASSERT_EQUAL_HEX8(0xEA, fake_register(CS_REG_HP_DETECT));
    // The headphone amplifier stays off until something is to be heard.
    TEST_ASSERT_BITS_HIGH(CS_PDN_HP, fake_register(CS_REG_PDN));
    TEST_ASSERT_BITS_LOW(CS_PDN_XTAL, fake_register(CS_REG_PDN));
}

static void test_volume_is_set_before_the_amplifier_can_be_powered(void)
{
    aka_cs43131_init();
    aka_cs43131_set_format(44100, 16);

    int volume = fake_find_write(CS_REG_PCM_VOL_A, 60, 0);
    int amplifier = fake_find_write(CS_REG_PAD_CFG, 0x02, 0);
    TEST_ASSERT_TRUE(volume >= 0 && amplifier > volume);
}

static void test_no_ack_fails_and_leaves_the_dac_off(void)
{
    fake_setup_t setup = fake_default_setup();
    setup.no_ack = true;
    fake_reset(setup);

    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, aka_cs43131_init());

    assert_logged("E cs43131: init failed (no ack)");
    TEST_ASSERT_FALSE(fake_rail_on());
    TEST_ASSERT_TRUE(fake_reset_asserted());
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_cs43131_set_volume_db(-20));
}

static void test_boot_goes_on_without_a_dac(void)
{
    fake_setup_t setup = fake_default_setup();
    setup.no_ack = true;
    fake_reset(setup);

    aka_boot_report(aka_modules_run());

    assert_logged("I aka_walkman: boot ok");
}

static void test_power_down_ends_in_reset_with_the_rail_off(void)
{
    aka_cs43131_init();
    aka_cs43131_set_format(48000, 24);
    int start = fake_event_count();

    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_power_down());

    int mute = fake_find_write(CS_REG_PCM_CTL1, 0xEF, start);
    int clocks = fake_find_write(CS_REG_PAD_CFG, 0x03, start);
    TEST_ASSERT_TRUE(mute >= 0 && clocks > mute);
    TEST_ASSERT_EQUAL(FAKE_RESET, fake_event(fake_event_count() - 2).kind);
    TEST_ASSERT_EQUAL(1, fake_event(fake_event_count() - 2).value);
    TEST_ASSERT_EQUAL(FAKE_RAIL, fake_event(fake_event_count() - 1).kind);
    TEST_ASSERT_EQUAL(0, fake_event(fake_event_count() - 1).value);
}

static void test_pll_stops_only_after_the_clock_left_it(void)
{
    aka_cs43131_init();
    aka_cs43131_set_format(44100, 16);
    int start = fake_event_count();

    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_power_down());

    int rc_clock = fake_find_write(CS_REG_CLOCKING, 0x06, start);
    int pll_stop = fake_find_write(CS_REG_PLL_START, 0x00, start);
    TEST_ASSERT_TRUE(rc_clock >= 0 && pll_stop > rc_clock);
}

static void test_init_works_again_after_power_down(void)
{
    uint32_t id = 0;
    uint8_t revision = 0;
    aka_cs43131_init();
    aka_cs43131_set_volume_db(-50);
    aka_cs43131_power_down();
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, cs43131_read_id(&id, &revision));

    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_init());

    TEST_ASSERT_EQUAL(ESP_OK, cs43131_read_id(&id, &revision));
    TEST_ASSERT_EQUAL_HEX32(0x43131, id);
    TEST_ASSERT_EQUAL_HEX8(60, fake_register(CS_REG_PCM_VOL_A));
}

static void test_init_when_already_on_changes_nothing(void)
{
    aka_cs43131_init();
    int count = fake_event_count();

    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_init());

    TEST_ASSERT_EQUAL(count, fake_event_count());
}

static void test_shutdown_registry_powers_the_dac_down(void)
{
    aka_cs43131_init();
    aka_cs43131_mute(false);

    aka_shutdown_run(1000);

    assert_logged("I core: shutdown cs43131 rc=ESP_OK");
    TEST_ASSERT_TRUE(fake_reset_asserted());
    TEST_ASSERT_FALSE(fake_rail_on());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_powers_up_in_order);
    RUN_TEST(test_init_configures_quiet_defaults);
    RUN_TEST(test_volume_is_set_before_the_amplifier_can_be_powered);
    RUN_TEST(test_no_ack_fails_and_leaves_the_dac_off);
    RUN_TEST(test_boot_goes_on_without_a_dac);
    RUN_TEST(test_power_down_ends_in_reset_with_the_rail_off);
    RUN_TEST(test_pll_stops_only_after_the_clock_left_it);
    RUN_TEST(test_init_works_again_after_power_down);
    RUN_TEST(test_init_when_already_on_changes_nothing);
    RUN_TEST(test_shutdown_registry_powers_the_dac_down);
    return UNITY_END();
}
