// What the sound card's screen hands to the looks' kit (ticket 056, E-3).
#include "aka_ble.h"
#include "aka_uac_screen.h"
#include "aka_power.h"
#include "aka_sd.h"
#include "aka_ui_priv.h"
#include "aka_wifi.h"
#include "fake_ui.h"
#include "look_spy.h"
#include "unity.h"

static int battery = AKA_SOC_UNKNOWN;
static aka_charge_state_t charge;
static bool wifi_up;
static bool bluetooth_on;
static bool sd_in;

aka_ble_state_t aka_ble_state(void)
{
    return bluetooth_on ? AKA_BLE_VISIBLE : AKA_BLE_OFF;
}

bool aka_sd_is_mounted(void)
{
    return sd_in;
}

bool aka_wifi_is_up(void)
{
    return wifi_up;
}

aka_power_status_t aka_power_status(void)
{
    return (aka_power_status_t){.soc_percent = (int8_t)battery, .state = charge};
}

static const char *shown(aka_uac_view_t view)
{
    aka_uac_screen_update(&view);
    aka_ui_redraw();
    fake_ui_pump();
    TEST_ASSERT_EQUAL(LOOK_SPY_NOTICE, look_spy.kind);
    TEST_ASSERT_EQUAL_STRING("USB DAC", look_spy.title);
    return look_spy.text;
}

void setUp(void)
{
    fake_ui_start();
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("usbdac"));
}

void tearDown(void) {}

static void test_says_what_the_host_does(void)
{
    TEST_ASSERT_EQUAL_STRING("No host - Host 0 dB - Max volume 60 - Hold pause: go back",
                             shown((aka_uac_view_t){.max_volume = 60}));
    TEST_ASSERT_EQUAL_STRING(
        "Waiting - Muted - Max volume 60 - Hold pause: go back",
        shown((aka_uac_view_t){.connected = true, .mute = true, .max_volume = 60}));
    const aka_uac_view_t playing = {.connected = true,
                                    .format = {.rate = 44100, .bits = 16, .on = true},
                                    .volume = -6 * 256,
                                    .max_volume = 60};
    TEST_ASSERT_EQUAL_STRING("44.1kHz 16bit - Host -6 dB - Max volume 60 - Hold pause: go back",
                             shown(playing));
    const aka_uac_view_t refused = {
        .connected = true, .format = {.rate = 192000, .bits = 24}, .max_volume = 60};
    TEST_ASSERT_EQUAL_STRING("192kHz 24bit - not possible - Max volume 60 - Hold pause: go back",
                             shown(refused));
    battery = 100;
    TEST_ASSERT_EQUAL_STRING(
        "No host - Host 0 dB - Max volume 60 - Hold pause: go back - Battery 100%",
        shown((aka_uac_view_t){.max_volume = 60}));
    charge = AKA_CHARGE_CHARGING;
    aka_ui_lock_set(true);
    TEST_ASSERT_EQUAL_STRING(
        "No host - Host 0 dB - Max volume 60 - Hold pause: go back - Battery 100% charging - Locked",
        shown((aka_uac_view_t){.max_volume = 60}));
    wifi_up = true;
    bluetooth_on = true;
    sd_in = true;
    TEST_ASSERT_EQUAL_STRING(
        "No host - Host 0 dB - Max volume 60 - Hold pause: go back - Wi-Fi - Bluetooth"
        " - SD card - Battery 100% charging - Locked",
        shown((aka_uac_view_t){.max_volume = 60}));
    aka_ui_lock_set(false);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_says_what_the_host_does);
    return UNITY_END();
}
