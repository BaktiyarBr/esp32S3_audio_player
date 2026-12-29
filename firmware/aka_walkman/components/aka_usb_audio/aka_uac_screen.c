// The screen of the mode. It takes the transport and volume keys, which do
// nothing here; MX4 goes back to the menus. Holding play/pause opens the source
// picker, which leaves the mode.
#include <stdio.h>
#include <string.h>

#include "aka_ble.h"
#include "aka_look.h"
#include "aka_power.h"
#include "aka_sd.h"
#include "aka_uac_flow.h"
#include "aka_uac_screen.h"
#include "aka_ui.h"
#include "aka_wifi.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "sdkconfig.h"

#define TAG "usb"
#define SCREEN "usbdac"
#define TITLE "USB DAC"
#define STATE_BYTES 24
#define TEXT_BYTES 224
#define BATTERY_BYTES 32
#define STATUS_BYTES 96

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static aka_uac_view_t shown; // under `lock`

static void stream_text(const aka_uac_view_t *view, char *out, size_t size)
{
    char rate[8];
    aka_uac_rate_text(view->format.rate, rate, sizeof(rate));
    if (!view->connected) {
        snprintf(out, size, "No host");
    } else if (view->format.rate == 0) {
        snprintf(out, size, "Waiting");
    } else {
        snprintf(out, size, "%skHz %ubit", rate, (unsigned)view->format.bits);
    }
}

// What the status bar showed, as far as it holds:
// " - Wi-Fi - Bluetooth - SD card - Battery 80% charging - Locked".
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
    snprintf(out, size, "%s%s%s%s%s", wifi ? " - Wi-Fi" : "", bluetooth ? " - Bluetooth" : "",
             aka_sd_is_mounted() ? " - SD card" : "", battery, aka_ui_locked() ? " - Locked" : "");
}

static void draw(void)
{
    portENTER_CRITICAL(&lock);
    const aka_uac_view_t view = shown;
    portEXIT_CRITICAL(&lock);
    char stream[STATE_BYTES];
    char host[STATE_BYTES];
    stream_text(&view, stream, sizeof(stream));
    if (view.format.rate != 0 && !view.format.on && view.connected) {
        snprintf(host, sizeof(host), "not possible"); // 24 bit above 96 kHz
    } else if (view.mute) {
        snprintf(host, sizeof(host), "Muted");
    } else {
        snprintf(host, sizeof(host), "Host %d dB", view.volume / 256);
    }
    char status[STATUS_BYTES];
    status_text(status, sizeof(status));
    char text[TEXT_BYTES];
    snprintf(text, sizeof(text), "%s - %s - Max volume %d - Hold pause: go back%s", stream, host,
             view.max_volume, status);
    aka_look_notice(AKA_LOOK_ICON_USB, TITLE, text);
}

static bool on_event(const aka_event_key_t *key)
{
    return key->key != AKA_KEY_MX4; // MX4 goes back as everywhere
}

static const aka_screen_ops_t OPS = {.on_event = on_event, .draw = draw};

AKA_SCREEN(usbdac, OPS);

void aka_uac_screen_update(const aka_uac_view_t *view)
{
    portENTER_CRITICAL(&lock);
    const bool other = view->connected != shown.connected || view->mute != shown.mute
                       || view->volume != shown.volume || view->max_volume != shown.max_volume
                       || view->format.on != shown.format.on
                       || view->format.rate != shown.format.rate
                       || view->format.bits != shown.format.bits;
    shown = *view;
    portEXIT_CRITICAL(&lock);
    if (other) {
        aka_ui_redraw();
    }
}

static void warn(esp_err_t err)
{
    // ESP_ERR_INVALID_STATE: the mode started at boot, before the UI ran.
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "screen rc=%s", esp_err_to_name(err));
    }
}

void aka_uac_screen_show(bool on)
{
    aka_ui_status_source(on ? AKA_ICON_USB : AKA_ICON_NOTE);
    // To take it away: back to it from whatever covers it, then one further.
    warn(aka_ui_show(SCREEN));
    if (!on) {
        warn(aka_ui_pop());
    }
}
