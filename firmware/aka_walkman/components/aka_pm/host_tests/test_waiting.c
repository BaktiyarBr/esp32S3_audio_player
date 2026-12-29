// What holds the display lit: the Wi-Fi setup network and a Bluetooth passkey.
// Both are stand-ins here; the power states are the real ones.
#include "../aka_wifi/aka_wifi_priv.h"
#include "aka_ble.h"
#include "aka_pm_priv.h"
#include "unity.h"

#define TIMEOUT_S 10

static bool setup_network_open;
static uint32_t passkey;

aka_wifi_status_t aka_wifi_core_status(void)
{
    return (aka_wifi_status_t){.ap = setup_network_open};
}

uint32_t aka_ble_passkey(void)
{
    return passkey;
}

void setUp(void)
{
    setup_network_open = false;
    passkey = AKA_BLE_NO_PASSKEY;
}

void tearDown(void) {}

// One look of the power task, with no control touched since time 0.
static aka_pm_view_t look(aka_pm_machine_t machine, uint32_t now_ms)
{
    return aka_pm_machine_step(machine, (aka_pm_conditions_t){
                                            .now_ms = now_ms,
                                            .backlight_timeout_s = TIMEOUT_S,
                                            .waiting_for_user = aka_pm_waiting_for_user(),
                                        });
}

static void test_nothing_to_read_is_no_wait(void)
{
    TEST_ASSERT_FALSE(aka_pm_waiting_for_user());
}

static void test_the_open_setup_network_is_a_wait(void)
{
    setup_network_open = true;
    TEST_ASSERT_TRUE(aka_pm_waiting_for_user());
}

static void test_every_passkey_is_a_wait(void)
{
    passkey = 0; // shown as 000000
    TEST_ASSERT_TRUE(aka_pm_waiting_for_user());
    passkey = 999999;
    TEST_ASSERT_TRUE(aka_pm_waiting_for_user());
}

// A phone may start pairing while the display is dark and powered down.
static void test_a_passkey_lights_a_dark_display_until_it_is_gone(void)
{
    aka_pm_view_t view = look(aka_pm_machine_init(0), 90000);
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_OFF, view.light);
    TEST_ASSERT_FALSE(view.display_on);

    passkey = 123456;
    view = look(view.machine, 90200);
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_FULL, view.light);
    TEST_ASSERT_TRUE(view.display_on);
    view = look(view.machine, 120000);
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_FULL, view.light);

    // Pairing is over: the normal timeout runs again, from that moment.
    passkey = AKA_BLE_NO_PASSKEY;
    view = look(view.machine, 129999);
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_FULL, view.light);
    view = look(view.machine, 130000);
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_DIM, view.light);
    view = look(view.machine, 130000 + AKA_PM_DIM_MS);
    TEST_ASSERT_EQUAL(AKA_PM_LIGHT_OFF, view.light);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_nothing_to_read_is_no_wait);
    RUN_TEST(test_the_open_setup_network_is_a_wait);
    RUN_TEST(test_every_passkey_is_a_wait);
    RUN_TEST(test_a_passkey_lights_a_dark_display_until_it_is_gone);
    return UNITY_END();
}
