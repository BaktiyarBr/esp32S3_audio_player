// What Wi-Fi puts on the display: the setup screen with the access point's
// password, and "Forget nets" from the settings menu. Plain C, tested on the
// host.
#include <stdio.h>
#include <string.h>

#include "aka_mode.h"
#include "aka_settings.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "aka_wifi_priv.h"
#include "esp_log.h"

#define TAG AKA_WIFI_TAG
#define ROW_ORDER 46 // below the Wi-Fi switch
#define SETUP_SCREEN "wifi_setup"

AKA_SETTING_ITEM(wifi_forget, "Forget nets", ROW_ORDER);

// Behind the port's lock: written by the Wi-Fi task, drawn by the UI task.
static char ap_name[AKA_WIFI_AP_SSID_BYTES];
static char ap_pass[AKA_WIFI_AP_PASS_DIGITS + 1];
// State of the UI task and, for `setup_shown`, read by the Wi-Fi task.
static volatile bool setup_shown;
static bool mx4_held;

void aka_wifi_port_setup_screen(const char *ssid, const char *pass)
{
    aka_wifi_port_lock();
    snprintf(ap_name, sizeof(ap_name), "%s", ssid != NULL ? ssid : "");
    snprintf(ap_pass, sizeof(ap_pass), "%s", pass != NULL ? pass : "");
    aka_wifi_port_unlock();
    esp_err_t err = ESP_OK;
    if (ssid != NULL) {
        err = aka_ui_show(SETUP_SCREEN);
    } else if (setup_shown) {
        err = aka_ui_pop();
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "screen rc=%s", esp_err_to_name(err));
    }
    aka_ui_redraw();
}

static void setup_draw(void)
{
    char name[sizeof(ap_name)];
    char pass[sizeof(ap_pass)];
    aka_wifi_port_lock();
    memcpy(name, ap_name, sizeof(name));
    memcpy(pass, ap_pass, sizeof(pass));
    aka_wifi_port_unlock();
    aka_ui_header(0, "WI-FI SETUP", NULL);
    if (name[0] == '\0') {
        aka_lcd_text(0, 16, AKA_LCD_FONT_6X8, "Setup is off");
        return;
    }
    aka_lcd_text(0, 9, AKA_LCD_FONT_6X8, "Join network:");
    aka_lcd_text(0, 18, AKA_LCD_FONT_4X6, name); // 16 characters: the small font
    aka_lcd_text(0, 25, AKA_LCD_FONT_6X8, "Password:");
    aka_lcd_text(0, 33, AKA_LCD_FONT_6X8, pass);
    aka_lcd_text(0, 42, AKA_LCD_FONT_4X6, "MX4: cancel");
}

static bool access_point_up(void)
{
    aka_wifi_port_lock();
    const bool up = ap_name[0] != '\0';
    aka_wifi_port_unlock();
    return up;
}

static void setup_enter(void)
{
    setup_shown = true;
    mx4_held = false;
    // Another screen covered this one when the access point closed: nothing is
    // left to show here.
    if (!access_point_up()) {
        const esp_err_t err = aka_ui_pop();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "screen rc=%s", esp_err_to_name(err));
        }
    }
}

static void setup_leave(void)
{
    setup_shown = false;
}

// Back closes the access point, so that it is never left up with its password
// unseen: it ends the setup mode, or, where the portal opened by itself in a
// network mode, switches Wi-Fi off.
static bool setup_event(const aka_event_key_t *key)
{
    if (key->key != AKA_KEY_MX4 || !access_point_up()) {
        return false; // with no access point, MX4 goes back as everywhere
    }
    if (key->action != AKA_KEY_RELEASE) {
        mx4_held = key->action == AKA_KEY_LONG; // the button lock
        return false;
    }
    if (mx4_held) {
        return false;
    }
    esp_err_t err;
    if (strcmp(aka_mode_current(), "setup") == 0) {
        err = aka_mode_request(AKA_MODE_LOCAL);
    } else {
        const aka_wifi_msg_t msg = {.type = AKA_WIFI_MSG_OFF};
        err = aka_wifi_send(&msg);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "cancel setup rc=%s", esp_err_to_name(err));
    }
    return true;
}

static const aka_screen_ops_t SETUP_OPS = {
    .on_enter = setup_enter,
    .on_leave = setup_leave,
    .on_event = setup_event,
    .draw = setup_draw,
};

AKA_SCREEN(wifi_setup, SETUP_OPS);

static void forget_draw(void)
{
    aka_ui_header(0, "FORGET WI-FI", NULL);
    aka_lcd_text(0, 12, AKA_LCD_FONT_6X8, "Forget all");
    aka_lcd_text(0, 20, AKA_LCD_FONT_6X8, "networks?");
    aka_lcd_text(0, 34, AKA_LCD_FONT_4X6, "Push: yes");
    aka_lcd_text(0, 42, AKA_LCD_FONT_4X6, "MX4:  no");
}

static bool forget_event(const aka_event_key_t *key)
{
    if (key->key != AKA_KEY_ENC || key->action != AKA_KEY_PUSH) {
        return false;
    }
    const esp_err_t err = aka_wifi_store_forget_all();
    const aka_wifi_msg_t msg = {.type = AKA_WIFI_MSG_SAVED};
    if (aka_wifi_send(&msg) != ESP_OK) {
        ESP_LOGW(TAG, "change not told");
    }
    aka_wifi_port_notice(err == ESP_OK ? "Forgotten" : "Not forgotten");
    const esp_err_t back = aka_ui_pop();
    if (back != ESP_OK) {
        ESP_LOGW(TAG, "screen rc=%s", esp_err_to_name(back));
    }
    return true;
}

static const aka_screen_ops_t FORGET_OPS = {.on_event = forget_event, .draw = forget_draw};

AKA_SCREEN(wifi_forget, FORGET_OPS);
