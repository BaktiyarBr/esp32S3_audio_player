// The Bluetooth screens: "bluetooth" (on or off, and what it is doing),
// "bt_paired" (the paired devices, to forget) and "bt_pair" (the passkey).
// Plain C, tested on the host.
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "aka_ble.h"
#include "aka_look.h"
#include "aka_screen_bluetooth_priv.h"
#include "aka_settings.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"

#define MENU_ORDER 70
#define MAIN_ROWS 2 // that can be chosen
#define ROW_SWITCH 0
#define ROW_PAIRED 1
#define ROW_NAME (-1) // above them, to read only, while Bluetooth is on
#define VALUE_BYTES 16
#define PASSKEY_BYTES 8 // "123 456"

static const char *TAG = AKA_BLE_SETTING;

// The rows of the settings menu.
AKA_SETTING_ITEM(bluetooth, "Bluetooth", 100);
AKA_SETTING_ITEM(bt_paired, "Paired", 110);

// State of the UI task only, but for `passkey_shown`. Not on its stack, which
// is small.
// The list values hold the selection only; the kit draws the rows.
static const char *const NO_ITEMS[] = {""};
static aka_list_t main_list;

static aka_ble_addr_t bonds[AKA_BLE_BONDS_MAX];
static int bond_count;
static char addresses[AKA_BLE_BONDS_MAX][AKA_BLE_ADDR_TEXT_BYTES];
static aka_list_t paired_list;
static aka_ble_addr_t chosen; // the device the popup asks about

static atomic_bool passkey_shown;
static bool mx4_held;

static void push_screen(const char *name)
{
    const esp_err_t err = aka_ui_push(name);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "screen=%s rc=%s", name, esp_err_to_name(err));
    }
}

static bool push_key(const aka_event_key_t *key)
{
    return key->key == AKA_KEY_ENC && key->action == AKA_KEY_PUSH;
}

// ---------------- "bluetooth" ----------------

static void main_enter(void)
{
    main_list = aka_list_init(NO_ITEMS, MAIN_ROWS, 1, AKA_LCD_FONT_6X8);
}

static bool main_event(const aka_event_key_t *key)
{
    const int steps = aka_list_steps(key);
    if (steps != 0) {
        main_list = aka_list_scroll(main_list, steps);
        aka_ui_redraw();
        return true;
    }
    if (!push_key(key)) {
        return false;
    }
    if (aka_list_selected(main_list) == ROW_PAIRED) {
        push_screen("bt_paired");
        return true;
    }
    const esp_err_t err = aka_ble_enable(!aka_ble_enabled());
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "switch rc=%s", esp_err_to_name(err));
        (void)aka_ui_toast("Bluetooth failed");
    }
    return true;
}

// The name to look for, the switch with what it is doing, and the devices.
static aka_look_row_t main_row(int index, void *ctx)
{
    static const char *const STATES[] = {
        [AKA_BLE_OFF] = "off", [AKA_BLE_VISIBLE] = "visible", [AKA_BLE_CONNECTED] = "connected"};
    static char text[VALUE_BYTES];
    const int lead = *(const int *)ctx;
    switch (index - lead) {
    case ROW_NAME: // the name the phone finds, without the '_' the type cannot write
        snprintf(text, sizeof(text), "%s", AKA_BLE_DEVICE_NAME);
        for (char *at = text; *at != '\0'; at++) {
            *at = *at == '_' ? ' ' : *at;
        }
        return (aka_look_row_t){.label = text};
    case ROW_SWITCH:
        return (aka_look_row_t){.label = "Bluetooth", .value = STATES[aka_ble_state()]};
    default: {
        aka_ble_addr_t unused[AKA_BLE_BONDS_MAX];
        snprintf(text, sizeof(text), "%d", aka_ble_bonds(unused, AKA_BLE_BONDS_MAX));
        return (aka_look_row_t){.label = "Paired", .value = text};
    }
    }
}

static void main_draw(void)
{
    int lead = aka_ble_state() == AKA_BLE_OFF ? 0 : 1;
    aka_look_rows(&(aka_look_list_t){.count = lead + MAIN_ROWS,
                                     .selected = lead + aka_list_selected(main_list),
                                     .row = main_row,
                                     .ctx = &lead,
                                     .values = true});
}

// ---------------- "bt_paired" ----------------

// The list keeps its place while the devices change.
static void fill_paired(void)
{
    bond_count = aka_ble_bonds(bonds, AKA_BLE_BONDS_MAX);
    for (int i = 0; i < bond_count; i++) {
        aka_ble_addr_format(&bonds[i], addresses[i]);
    }
    paired_list.count = bond_count > 0 ? bond_count + 1 : 0;
    paired_list = aka_list_scroll(paired_list, 0); // back into range
}

static void paired_enter(void)
{
    paired_list = aka_list_init(NO_ITEMS, 0, 1, AKA_LCD_FONT_6X8);
    fill_paired();
}

static void forget_one(bool selected, void *ctx)
{
    (void)ctx;
    const esp_err_t err = selected ? aka_ble_forget(&chosen) : ESP_OK;
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        ESP_LOGE(TAG, "forget rc=%s", esp_err_to_name(err));
        (void)aka_ui_toast("Not forgotten");
    }
    aka_ui_redraw();
}

static void forget_all(bool selected, void *ctx)
{
    (void)ctx;
    const esp_err_t err = selected ? aka_ble_forget_all() : ESP_OK;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "forget all rc=%s", esp_err_to_name(err));
        (void)aka_ui_toast("Not forgotten");
    }
    aka_ui_redraw();
}

static bool paired_event(const aka_event_key_t *key)
{
    const int steps = aka_list_steps(key);
    if (steps != 0) {
        paired_list = aka_list_scroll(paired_list, steps);
        aka_ui_redraw();
        return true;
    }
    const int selected = aka_list_selected(paired_list);
    if (!push_key(key) || selected < 0) {
        return false;
    }
    esp_err_t err;
    if (selected < bond_count) {
        chosen = bonds[selected];
        err = aka_ui_popup("Forget this device?", forget_one, NULL);
    } else {
        err = aka_ui_popup("Forget all devices?", forget_all, NULL);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "popup rc=%s", esp_err_to_name(err));
    }
    return true;
}

// The devices, and below them "Forget all".
static aka_look_row_t paired_row(int index, void *ctx)
{
    (void)ctx;
    return (aka_look_row_t){.label = index < bond_count ? addresses[index] : "Forget all"};
}

static void paired_draw(void)
{
    fill_paired();
    if (bond_count == 0) {
        aka_look_notice(AKA_LOOK_ICON_BLUETOOTH, "Paired", "No devices");
        return;
    }
    aka_look_rows(&(aka_look_list_t){
        .count = paired_list.count, .selected = aka_list_selected(paired_list), .row = paired_row});
}

// ---------------- "bt_pair" ----------------

bool aka_screen_bluetooth_passkey_shown(void)
{
    return atomic_load(&passkey_shown);
}

static void pair_enter(void)
{
    mx4_held = false;
    atomic_store(&passkey_shown, true);
    // Left under another screen until the pairing was over.
    if (aka_ble_passkey() == AKA_BLE_NO_PASSKEY) {
        (void)aka_ui_pop();
    }
}

static void pair_leave(void)
{
    atomic_store(&passkey_shown, false);
}

// Every key stays here: only the back key does something, it refuses.
static bool pair_event(const aka_event_key_t *key)
{
    if (key->key != AKA_KEY_MX4) {
        return true;
    }
    if (key->action != AKA_KEY_RELEASE) {
        mx4_held = key->action == AKA_KEY_LONG; // the button lock, not "back"
    } else if (!mx4_held) {
        aka_ble_reject_pairing();
    }
    return true;
}

// A line in the middle of the screen.
static void centred(const char *text, int y, aka_ink_t ink)
{
    aka_type_mini(text, (AKA_LCD_WIDTH - aka_type_mini_width(text)) / 2, y, ink);
}

// The passkey as large as there is room for, with what to do with it.
static void pair_draw(void)
{
    const uint32_t passkey = aka_ble_passkey();
    if (passkey == AKA_BLE_NO_PASSKEY) {
        aka_look_notice(AKA_LOOK_ICON_BLUETOOTH, "Bluetooth", "");
        return;
    }
    char text[PASSKEY_BYTES];
    snprintf(text, sizeof(text), "%03u %03u", (unsigned)(passkey / 1000 % 1000),
             (unsigned)(passkey % 1000));
    if (aka_look() == AKA_LOOK_LOUD) {
        centred("Pair: type it on", 1, AKA_INK_DARK);
        centred("the other device", 7, AKA_INK_DARK);
        aka_look_poster(2, 14, 80, 23, text);
        aka_type_rect(0, 39, AKA_LCD_WIDTH, 9, AKA_INK_DARK);
        centred("Back: cancel", 41, AKA_INK_CLEAR);
        return;
    }
    aka_type_box(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT, AKA_INK_DARK); // a frame
    aka_type_box(3, 3, 78, 42, AKA_INK_CLEAR);
    centred("Pair: type it on", 5, AKA_INK_DARK);
    centred("the other device", 11, AKA_INK_DARK);
    aka_look_poster(6, 18, 72, 16, text);
    aka_type_rect(3, 36, 78, 1, AKA_INK_DARK);
    centred("Back: cancel", 39, AKA_INK_DARK);
}

static const aka_screen_ops_t MAIN_OPS = {
    .on_enter = main_enter, .on_event = main_event, .draw = main_draw};
static const aka_screen_ops_t PAIRED_OPS = {
    .on_enter = paired_enter, .on_event = paired_event, .draw = paired_draw};
static const aka_screen_ops_t PAIR_OPS = {
    .on_enter = pair_enter, .on_leave = pair_leave, .on_event = pair_event, .draw = pair_draw};

AKA_SCREEN(bluetooth, MAIN_OPS);
AKA_SCREEN(bt_paired, PAIRED_OPS);
AKA_SCREEN(bt_pair, PAIR_OPS);
AKA_MENU_ITEM("Bluetooth", bluetooth, MENU_ORDER);
