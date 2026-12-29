// The Bluetooth screens on the real UI, over a stand-in for aka_ble (ticket
// 030, FR-2 and FR-5).
#include <stdio.h>
#include <string.h>

#include "aka_ble.h"
#include "aka_screen_bluetooth_priv.h"
#include "aka_settings.h"
#include "fake_ui.h"
#include "look_spy.h"
#include "unity.h"

static struct {
    bool enabled;
    int switches;
    aka_ble_addr_t bonds[AKA_BLE_BONDS_MAX];
    int count;
    aka_ble_addr_t forgotten;
    int forgets;
    int forget_alls;
    uint32_t passkey;
    int rejects;
} ble;

bool aka_ble_enabled(void)
{
    return ble.enabled;
}

esp_err_t aka_ble_enable(bool on)
{
    ble.enabled = on;
    ble.switches++;
    return ESP_OK;
}

aka_ble_state_t aka_ble_state(void)
{
    return ble.enabled ? AKA_BLE_VISIBLE : AKA_BLE_OFF;
}
uint32_t aka_ble_passkey(void)
{
    return ble.passkey;
}
void aka_ble_reject_pairing(void)
{
    ble.rejects++;
}

int aka_ble_bonds(aka_ble_addr_t *out, int max)
{
    const int count = ble.count < max ? ble.count : max;
    memcpy(out, ble.bonds, (size_t)count * sizeof(out[0]));
    return count;
}

esp_err_t aka_ble_forget(const aka_ble_addr_t *addr)
{
    ble.forgotten = *addr;
    ble.forgets++;
    ble.count--;
    return ESP_OK;
}

esp_err_t aka_ble_forget_all(void)
{
    ble.count = 0;
    ble.forget_alls++;
    return ESP_OK;
}

void aka_ble_addr_format(const aka_ble_addr_t *addr, char out[AKA_BLE_ADDR_TEXT_BYTES])
{
    snprintf(out, AKA_BLE_ADDR_TEXT_BYTES, "C0:00:00:00:00:%02X", addr->val[0]);
}

static const char *top(void)
{
    return fake_ui.ui.stack[fake_ui.ui.depth - 1]->name;
}

static void show(const char *name)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show(name));
    fake_ui_pump();
}

static void push_knob(void)
{
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
}

static void turn(int steps)
{
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, steps);
}

static void click_back(void)
{
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
}

void setUp(void)
{
    memset(&ble, 0, sizeof(ble));
    ble.passkey = AKA_BLE_NO_PASSKEY;
    fake_ui_start();
}

void tearDown(void) {}

static void two_devices(void)
{
    ble.count = 2;
    ble.bonds[0].val[0] = 1;
    ble.bonds[1].val[0] = 2;
}

static void test_the_settings_menu_gets_both_rows(void)
{
    const aka_setting_item_t *rows[8];
    const int count = aka_settings_items(rows, 8);

    TEST_ASSERT_EQUAL(2, count);
    TEST_ASSERT_EQUAL_STRING("bluetooth", rows[0]->target);
    TEST_ASSERT_EQUAL_STRING("Bluetooth", rows[0]->label);
    TEST_ASSERT_EQUAL_STRING("bt_paired", rows[1]->target);
    TEST_ASSERT_EQUAL_STRING("Paired", rows[1]->label);
}

static void test_the_knob_switches_bluetooth(void)
{
    show("bluetooth");

    push_knob();
    TEST_ASSERT_TRUE(ble.enabled);
    push_knob();
    TEST_ASSERT_FALSE(ble.enabled);
    TEST_ASSERT_EQUAL(2, ble.switches);
}

static void test_the_second_row_opens_the_paired_devices(void)
{
    show("bluetooth");

    turn(1);
    push_knob();

    TEST_ASSERT_EQUAL_STRING("bt_paired", top());
    TEST_ASSERT_EQUAL(0, ble.switches);
}

static void test_a_device_is_forgotten_only_after_yes(void)
{
    two_devices();
    show("bt_paired");
    turn(1);

    push_knob();
    click_back();
    TEST_ASSERT_EQUAL(0, ble.forgets);
    push_knob();
    push_knob();

    TEST_ASSERT_EQUAL(1, ble.forgets);
    TEST_ASSERT_EQUAL(2, ble.forgotten.val[0]);
    TEST_ASSERT_EQUAL_STRING("bt_paired", top());
}

static void test_forget_all_is_the_last_row(void)
{
    two_devices();
    show("bt_paired");

    turn(5);
    push_knob();
    push_knob();

    TEST_ASSERT_EQUAL(1, ble.forget_alls);
    TEST_ASSERT_EQUAL(0, ble.forgets);
}

static void test_an_empty_list_has_nothing_to_push(void)
{
    show("bt_paired");
    const int depth = fake_ui.ui.depth;

    push_knob();
    push_knob();

    TEST_ASSERT_EQUAL(0, ble.forgets + ble.forget_alls);
    TEST_ASSERT_EQUAL(depth, fake_ui.ui.depth);
}

static void test_the_passkey_screen_refuses_with_back(void)
{
    ble.passkey = 42;
    show("bt_pair");
    TEST_ASSERT_TRUE(aka_screen_bluetooth_passkey_shown());

    push_knob();
    TEST_ASSERT_EQUAL_STRING("bt_pair", top());
    TEST_ASSERT_EQUAL(0, ble.rejects);
    click_back();

    TEST_ASSERT_EQUAL(1, ble.rejects);
}

static void test_holding_back_for_the_lock_refuses_nothing(void)
{
    ble.passkey = 123456;
    show("bt_pair");

    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_LONG, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);

    TEST_ASSERT_EQUAL(0, ble.rejects);
}

// ticket 056, E-3
static void test_the_rows_and_notices(void)
{
    ble.enabled = true;
    two_devices();
    show("bluetooth");
    TEST_ASSERT_EQUAL_INT(3, look_spy.count);
    TEST_ASSERT_EQUAL_STRING("aka walkman", look_spy_row(0));
    TEST_ASSERT_EQUAL_STRING("Bluetooth=visible", look_spy_row(1));
    TEST_ASSERT_EQUAL_STRING("Paired=2", look_spy_row(2));
    // The name stands above the chosen row, where both looks show it.
    TEST_ASSERT_EQUAL_INT(1, look_spy.selected);
    turn(-5);
    TEST_ASSERT_EQUAL_INT(1, look_spy.selected); // the name is only to read
    turn(5);
    TEST_ASSERT_EQUAL_INT(2, look_spy.selected);
    push_knob();
    TEST_ASSERT_EQUAL_STRING("C0:00:00:00:00:01", look_spy_row(0));
    TEST_ASSERT_EQUAL_STRING("C0:00:00:00:00:02", look_spy_row(1));
    TEST_ASSERT_EQUAL_STRING("Forget all", look_spy_row(2));
    ble.count = 0;
    show("bt_paired");
    aka_ui_redraw();
    fake_ui_pump();
    TEST_ASSERT_EQUAL(LOOK_SPY_NOTICE, look_spy.kind);
    TEST_ASSERT_EQUAL_STRING("No devices", look_spy.text);
}

static void test_the_passkey_is_a_poster_with_what_to_do(void)
{
    ble.passkey = 4217;
    for (int look = AKA_LOOK_CASSETTE; look <= AKA_LOOK_LOUD; look++) {
        aka_look_set((aka_look_t)look);
        show("bt_pair");
        aka_ui_redraw();
        fake_ui_pump();
        TEST_ASSERT_TRUE(look_spy_drew("004 217"));
        TEST_ASSERT_TRUE(look_spy_drew("the other device"));
        TEST_ASSERT_TRUE(look_spy_drew("Back: cancel"));
    }
    aka_look_set(AKA_LOOK_CASSETTE);
}

static void test_a_passkey_screen_without_a_pairing_goes_away(void)
{
    show("bluetooth");

    show("bt_pair");

    TEST_ASSERT_EQUAL_STRING("bluetooth", top());
    TEST_ASSERT_FALSE(aka_screen_bluetooth_passkey_shown());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_settings_menu_gets_both_rows);
    RUN_TEST(test_the_knob_switches_bluetooth);
    RUN_TEST(test_the_second_row_opens_the_paired_devices);
    RUN_TEST(test_a_device_is_forgotten_only_after_yes);
    RUN_TEST(test_forget_all_is_the_last_row);
    RUN_TEST(test_an_empty_list_has_nothing_to_push);
    RUN_TEST(test_the_passkey_screen_refuses_with_back);
    RUN_TEST(test_holding_back_for_the_lock_refuses_nothing);
    RUN_TEST(test_the_rows_and_notices);
    RUN_TEST(test_the_passkey_is_a_poster_with_what_to_do);
    RUN_TEST(test_a_passkey_screen_without_a_pairing_goes_away);
    return UNITY_END();
}
