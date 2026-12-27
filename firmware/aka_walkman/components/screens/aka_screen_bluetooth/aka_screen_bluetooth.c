// The Bluetooth screens: "bluetooth" (on or off, and what it is doing),
// "bt_paired" (the paired devices, to forget) and "bt_pair" (the passkey).
// Plain C, tested on the host.
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "aka_ble.h"
#include "aka_screen_bluetooth_priv.h"
#include "aka_settings.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"

#define MENU_ORDER 70
#define ROW(n) (AKA_UI_ROW_PIXELS * (n))
#define CELL_WIDTH 6

#define MAIN_ROWS 2
#define ROW_SWITCH 0
#define ROW_PAIRED 1
#define ROW_BYTES 15 // 14 cells
#define STATE_Y 30
#define NAME_Y 38

#define PAIRED_ROWS 6 // of 6 pixels each
#define PAIRED_ITEMS (AKA_BLE_BONDS_MAX + 1) // and "Forget all"

#define PASSKEY_Y 16
#define HINT_Y 30
#define CANCEL_Y 40

static const char *TAG = AKA_BLE_SETTING;

// The rows of the settings menu.
AKA_SETTING_ITEM(bluetooth, "Bluetooth", 100);
AKA_SETTING_ITEM(bt_paired, "Paired", 110);

// State of the UI task only, but for `passkey_shown`. Not on its stack, which
// is small.
static char main_rows[MAIN_ROWS][ROW_BYTES];
static const char *main_items[MAIN_ROWS];
static aka_list_t main_list;

static aka_ble_addr_t bonds[AKA_BLE_BONDS_MAX];
static int bond_count;
static char addresses[AKA_BLE_BONDS_MAX][AKA_BLE_ADDR_TEXT_BYTES];
static const char *paired_items[PAIRED_ITEMS];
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

static void fill_main(void)
{
    aka_ble_addr_t unused[AKA_BLE_BONDS_MAX];
    snprintf(main_rows[ROW_SWITCH], ROW_BYTES, "%-11s%3s", "Bluetooth",
             aka_ble_enabled() ? "on" : "off");
    snprintf(main_rows[ROW_PAIRED], ROW_BYTES, "%-11s%3d", "Paired",
             aka_ble_bonds(unused, AKA_BLE_BONDS_MAX));
    for (int i = 0; i < MAIN_ROWS; i++) {
        main_items[i] = main_rows[i];
    }
}

static void main_enter(void)
{
    main_list = aka_list_init(main_items, MAIN_ROWS, MAIN_ROWS, AKA_LCD_FONT_6X8);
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

static void main_draw(void)
{
    static const char *const STATES[] = {
        [AKA_BLE_OFF] = "off", [AKA_BLE_VISIBLE] = "visible", [AKA_BLE_CONNECTED] = "connected"};
    aka_ui_header(0, "BLUETOOTH", NULL);
    fill_main();
    aka_list_draw(main_list, ROW(1));
    const aka_ble_state_t state = aka_ble_state();
    aka_lcd_text(0, STATE_Y, AKA_LCD_FONT_4X6, STATES[state]);
    if (state != AKA_BLE_OFF) {
        aka_lcd_text(0, NAME_Y, AKA_LCD_FONT_4X6, AKA_BLE_DEVICE_NAME);
    }
}

// ---------------- "bt_paired" ----------------

// The list keeps its place while the devices change.
static void fill_paired(void)
{
    bond_count = aka_ble_bonds(bonds, AKA_BLE_BONDS_MAX);
    for (int i = 0; i < bond_count; i++) {
        aka_ble_addr_format(&bonds[i], addresses[i]);
        paired_items[i] = addresses[i];
    }
    if (bond_count > 0) {
        paired_items[bond_count] = "Forget all";
    }
    paired_list.count = bond_count > 0 ? bond_count + 1 : 0;
    paired_list = aka_list_scroll(paired_list, 0); // back into range
}

static void paired_enter(void)
{
    paired_list = aka_list_init(paired_items, 0, PAIRED_ROWS, AKA_LCD_FONT_4X6);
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

static void paired_draw(void)
{
    aka_ui_header(0, "PAIRED", NULL);
    fill_paired();
    if (bond_count == 0) {
        aka_lcd_text(0, ROW(2), AKA_LCD_FONT_6X8, "No devices");
        return;
    }
    aka_list_draw(paired_list, ROW(1));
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

static void pair_draw(void)
{
    aka_ui_header(0, "BLUETOOTH", NULL);
    const uint32_t passkey = aka_ble_passkey();
    if (passkey == AKA_BLE_NO_PASSKEY) {
        return;
    }
    char text[ROW_BYTES];
    snprintf(text, sizeof(text), "PAIR %06u", (unsigned)(passkey % 1000000));
    const int width = (int)strlen(text) * CELL_WIDTH;
    aka_lcd_text((AKA_LCD_WIDTH - width) / 2, PASSKEY_Y, AKA_LCD_FONT_6X8, text);
    aka_lcd_text(0, HINT_Y, AKA_LCD_FONT_4X6, "Type it on the other");
    aka_lcd_text(0, HINT_Y + 6, AKA_LCD_FONT_4X6, "device");
    aka_lcd_text(0, CANCEL_Y + 2, AKA_LCD_FONT_4X6, "Back: cancel");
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
