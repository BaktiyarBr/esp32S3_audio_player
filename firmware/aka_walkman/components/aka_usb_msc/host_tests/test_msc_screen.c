// What the USB storage screens hand to the looks' kit (ticket 056, E-3).
#include <stdio.h>

#include "aka_mode.h"
#include "aka_msc_session.h"
#include "aka_msc_usb.h"
#include "aka_ble.h"
#include "aka_power.h"
#include "aka_sd.h"
#include "aka_ui_priv.h"
#include "aka_wifi.h"
#include "fake_ui.h"
#include "look_spy.h"
#include "unity.h"

static bool connected;
static char requested[16];

bool aka_msc_usb_connected(void)
{
    return connected;
}

static bool owns_card;

bool aka_msc_session_owns_card(void)
{
    return owns_card;
}

static const char *mode = "local";

const char *aka_mode_current(void)
{
    return mode;
}

esp_err_t aka_mode_request(const char *name)
{
    snprintf(requested, sizeof(requested), "%s", name);
    return ESP_OK;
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

bool aka_wifi_is_up(void)
{
    return wifi_up;
}

aka_power_status_t aka_power_status(void)
{
    return (aka_power_status_t){.soc_percent = (int8_t)battery, .state = charge};
}

static void show(const char *name)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show(name));
    aka_ui_redraw();
    fake_ui_pump();
}

void setUp(void)
{
    owns_card = true;
    wifi_up = false;
    bluetooth_on = false;
    sd_in = false;
    connected = false;
    requested[0] = '\0';
    fake_ui_start();
}

void tearDown(void) {}

static void test_says_what_to_do_with_the_cable(void)
{
    show("usb_storage");
    TEST_ASSERT_EQUAL(LOOK_SPY_NOTICE, look_spy.kind);
    TEST_ASSERT_EQUAL_STRING("USB storage", look_spy.title);
    TEST_ASSERT_EQUAL_STRING("Plug charge port into a computer. Hold pause: go back",
                             look_spy.text);
    connected = true;
    battery = 55;
    aka_ui_redraw();
    fake_ui_pump();
    TEST_ASSERT_EQUAL_STRING("Eject it on the computer, or hold pause and Local SD. - Battery 55%",
                             look_spy.text);
    charge = AKA_CHARGE_CHARGING;
    aka_ui_lock_set(true);
    aka_ui_redraw();
    fake_ui_pump();
    TEST_ASSERT_EQUAL_STRING("Eject it on the computer, or hold pause and Local SD."
                             " - Battery 55% charging - Locked",
                             look_spy.text);
    wifi_up = true;
    bluetooth_on = true;
    aka_ui_redraw();
    fake_ui_pump();
    TEST_ASSERT_EQUAL_STRING("Eject it on the computer, or hold pause and Local SD."
                             " - Wi-Fi - Bluetooth - Battery 55% charging - Locked",
                             look_spy.text);
    aka_ui_lock_set(false);
    wifi_up = false;
    bluetooth_on = false;
}

static void test_the_question_says_what_the_status_bar_showed(void)
{
    owns_card = false; // the question comes before the computer has the card
    sd_in = true;
    wifi_up = true;
    bluetooth_on = true;
    battery = 55;
    charge = AKA_CHARGE_CHARGING;
    show("usbshare");
    TEST_ASSERT_EQUAL_STRING("use the card? - Wi-Fi - Bluetooth - SD card - Battery 55% charging",
                             look_spy.text);
    mode = "usb_dac";
    aka_ui_redraw();
    fake_ui_pump();
    TEST_ASSERT_EQUAL_STRING(
        "use the card? - USB - Wi-Fi - Bluetooth - SD card - Battery 55% charging", look_spy.text);
    mode = "local";
}

static void test_asks_before_the_card_goes(void)
{
    show("usbshare");
    TEST_ASSERT_EQUAL(LOOK_SPY_CONFIRM, look_spy.kind);
    TEST_ASSERT_EQUAL_STRING("Let a computer", look_spy.title);
    TEST_ASSERT_EQUAL_STRING("use the card? - Battery 55% charging", look_spy.text);
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
    TEST_ASSERT_EQUAL_STRING("usb_storage", requested);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_says_what_to_do_with_the_cable);
    RUN_TEST(test_the_question_says_what_the_status_bar_showed);
    RUN_TEST(test_asks_before_the_card_goes);
    return UNITY_END();
}
