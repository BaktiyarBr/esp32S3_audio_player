// What the DLNA screen hands to the looks' kit (ticket 056, E-3).
#include <stdio.h>

#include "aka_ble.h"
#include "aka_dlna_priv.h"
#include "aka_mode.h"
#include "aka_power.h"
#include "aka_sd.h"
#include "aka_ui_priv.h"
#include "fake_ui.h"
#include "look_spy.h"
#include "unity.h"

static const char *mode;
static char requested[16];

const char *aka_mode_current(void)
{
    return mode;
}

esp_err_t aka_mode_request(const char *name)
{
    snprintf(requested, sizeof(requested), "%s", name);
    return ESP_OK;
}

const char *aka_dlna_name(void)
{
    return "aka_walkman";
}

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

aka_power_status_t aka_power_status(void)
{
    return (aka_power_status_t){.soc_percent = (int8_t)battery, .state = charge};
}

bool aka_wifi_is_up(void)
{
    return wifi_up;
}

static void show(const char *current)
{
    mode = current;
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("dlna"));
    aka_ui_redraw();
    fake_ui_pump();
}

void setUp(void)
{
    requested[0] = '\0';
    wifi_up = false;
    fake_ui_start();
    aka_look_set(AKA_LOOK_CASSETTE);
}

void tearDown(void) {}

static void test_off_says_how_to_switch_it_on(void)
{
    show("local");
    TEST_ASSERT_EQUAL(LOOK_SPY_NOTICE, look_spy.kind);
    TEST_ASSERT_EQUAL_STRING("DLNA off", look_spy.title);
    TEST_ASSERT_EQUAL_STRING("Renderer off - Push: on", look_spy.text);
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
    TEST_ASSERT_EQUAL_STRING(AKA_DLNA_MODE, requested);
}

static void test_on_says_the_name_to_look_for(void)
{
    show(AKA_DLNA_MODE);
    TEST_ASSERT_EQUAL_STRING("DLNA on", look_spy.title);
    TEST_ASSERT_EQUAL_STRING("Play to: aka walkman - Push: off - No Wi-Fi", look_spy.text);
    battery = 80;
    wifi_up = true;
    show("airplay");
    TEST_ASSERT_EQUAL_STRING("Play to: aka walkman - With AirPlay - Wi-Fi - Battery 80%",
                             look_spy.text);
}

static void test_says_what_the_status_bar_showed(void)
{
    battery = 80;
    charge = AKA_CHARGE_CHARGING;
    aka_ui_lock_set(true);
    show(AKA_DLNA_MODE);
    TEST_ASSERT_EQUAL_STRING(
        "Play to: aka walkman - Push: off - No Wi-Fi - Battery 80% charging - Locked",
        look_spy.text);
    wifi_up = true;
    bluetooth_on = true;
    sd_in = true;
    show(AKA_DLNA_MODE);
    TEST_ASSERT_EQUAL_STRING("Play to: aka walkman - Push: off - Wi-Fi - Bluetooth - SD card"
                             " - Battery 80% charging - Locked",
                             look_spy.text);
    aka_ui_lock_set(false);
}

static void test_says_that_the_sound_comes_from_usb(void)
{
    battery = AKA_SOC_UNKNOWN;
    show("usb_dac");
    TEST_ASSERT_EQUAL_STRING("Renderer off - Push: on - USB", look_spy.text);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_off_says_how_to_switch_it_on);
    RUN_TEST(test_on_says_the_name_to_look_for);
    RUN_TEST(test_says_that_the_sound_comes_from_usb);
    RUN_TEST(test_says_what_the_status_bar_showed);
    return UNITY_END();
}
