// Main menu "DLNA": the screen that turns the renderer on and off and shows the
// name to look for. Pushing the knob switches between its mode and local.
#include <stdio.h>
#include <string.h>

#include "aka_ble.h"
#include "aka_dlna_priv.h"
#include "aka_events.h"
#include "aka_look.h"
#include "aka_mode.h"
#include "aka_power.h"
#include "aka_sd.h"
#include "aka_ui.h"
#include "aka_wifi.h"
#include "esp_log.h"
#include "sdkconfig.h"

#define TAG "dlna"
#define TEXT_BYTES 224
#define BATTERY_BYTES 32
#define STATUS_BYTES 96
#define MENU_ORDER 61
#define DAC_MODE "usb_dac" // aka_usb_audio's

static bool with_airplay(void)
{
    return strcmp(aka_mode_current(), "airplay") == 0;
}

static bool on(void)
{
    return with_airplay() || strcmp(aka_mode_current(), AKA_DLNA_MODE) == 0;
}

// What the status bar showed, as far as it holds:
// " - USB - Wi-Fi - Bluetooth - SD card - Battery 80% charging - Locked".
static void status_text(char *out, size_t size)
{
    bool wifi = false;
    bool bluetooth = false;
#if CONFIG_AKA_WIFI
    wifi = aka_wifi_is_up();
#endif
#if CONFIG_AKA_BLE
    bluetooth = aka_ble_state() != AKA_BLE_OFF;
#endif
    const aka_power_status_t power = aka_power_status();
    char battery[BATTERY_BYTES] = "";
    if (power.soc_percent >= 0) {
        snprintf(battery, sizeof(battery), " - Battery %d%%%s", power.soc_percent,
                 power.state == AKA_CHARGE_CHARGING ? " charging" : "");
    }
    const bool usb = strcmp(aka_mode_current(), DAC_MODE) == 0; // the sound's source
    snprintf(out, size, "%s%s%s%s%s%s", usb ? " - USB" : "", wifi ? " - Wi-Fi" : "",
             bluetooth ? " - Bluetooth" : "", aka_sd_is_mounted() ? " - SD card" : "", battery,
             aka_ui_locked() ? " - Locked" : "");
}

// The name to look for on the phone, what a push does and the status. Without
// Wi-Fi nothing can find the player, so that is said.
static void draw(void)
{
    char status[STATUS_BYTES];
    status_text(status, sizeof(status));
    char text[TEXT_BYTES];
    if (!on()) {
        snprintf(text, sizeof(text), "Renderer off - Push: on%s", status);
        aka_look_notice(AKA_LOOK_ICON_DLNA, "DLNA off", text);
        return;
    }
    snprintf(text, sizeof(text), "Play to: %s - %s%s%s", aka_dlna_name(),
             with_airplay() ? "With AirPlay" : "Push: off", aka_wifi_is_up() ? "" : " - No Wi-Fi",
             status);
    for (char *at = text; *at != '\0'; at++) {
        *at = *at == '_' ? ' ' : *at; // the type cannot write it
    }
    aka_look_notice(AKA_LOOK_ICON_DLNA, "DLNA on", text);
}

static bool event(const aka_event_key_t *key)
{
    // Beside AirPlay the renderer goes off with it, not from here.
    if (key->key != AKA_KEY_ENC || key->action != AKA_KEY_PUSH || with_airplay()) {
        return false;
    }
    const esp_err_t err = aka_mode_request(on() ? AKA_MODE_LOCAL : AKA_DLNA_MODE);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mode rc=%s", esp_err_to_name(err));
    }
    aka_ui_redraw();
    return true;
}

static const aka_screen_ops_t OPS = {.draw = draw, .on_event = event};

AKA_SCREEN(dlna, OPS);
AKA_MENU_ITEM("DLNA", dlna, MENU_ORDER);
