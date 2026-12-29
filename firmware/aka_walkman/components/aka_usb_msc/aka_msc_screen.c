// What the display says while the computer has the card, and the menu entry
// that starts it. Every key is taken while the card is away: there is nothing
// to browse or to play. Holding play/pause still opens the source picker, which
// is how one gets back without the computer.
#include <stdio.h>
#include <string.h>

#include "aka_ble.h"
#include "aka_extra_priv.h"
#include "aka_look.h"
#include "aka_mode.h"
#include "aka_msc_screen.h"
#include "aka_msc_session.h"
#include "aka_msc_usb.h"
#include "aka_power.h"
#include "aka_sd.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "aka_wifi.h"
#include "esp_log.h"
#include "sdkconfig.h"

#define SCREEN "usb_storage"
#define MODE_NAME "usb_storage"
#define DAC_MODE "usb_dac" // aka_usb_audio's
#define TITLE "USB storage"
#define MENU_TITLE "USB storage"
#define MENU_ORDER 55 // below "Sources"
#define TEXT_BYTES 192
#define BATTERY_BYTES 32
#define STATUS_BYTES 96

static const char *TAG = AKA_MSC_TAG;

static bool closing; // the UI task's: a pop is on its way

// What the status bar showed, as far as it holds:
// " - USB - Wi-Fi - Bluetooth - SD card - Battery 80% charging - Locked".
static void status_text(char *out, size_t size)
{
    // The status bar's source and card icons, for the question before the card
    // goes: the sound card mode, and the card while it is the player's.
    const bool usb = strcmp(aka_mode_current(), DAC_MODE) == 0;
    const bool card = aka_sd_is_mounted() && !aka_msc_session_owns_card();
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
    snprintf(out, size, "%s%s%s%s%s%s", usb ? " - USB" : "", wifi ? " - Wi-Fi" : "",
             bluetooth ? " - Bluetooth" : "", card ? " - SD card" : "", battery,
             aka_ui_locked() ? " - Locked" : "");
}

static void draw(void)
{
    const char *what = aka_msc_usb_connected()
                           ? "Eject it on the computer, or hold pause and Local SD."
                           : "Plug charge port into a computer. Hold pause: go back";
    char status[STATUS_BYTES];
    status_text(status, sizeof(status));
    char text[TEXT_BYTES];
    snprintf(text, sizeof(text), "%s%s", what, status);
    aka_look_notice(AKA_LOOK_ICON_USB, TITLE, text);
    // The mode is over. Closed from here only, so that it is popped once.
    if (!aka_msc_session_owns_card() && !closing) {
        closing = aka_ui_pop() == ESP_OK;
    }
}

static bool on_event(const aka_event_key_t *key)
{
    (void)key;
    return true;
}

static void reset_closing(void)
{
    closing = false;
}

static const aka_screen_ops_t STORAGE_OPS = {
    .on_enter = reset_closing,
    .on_leave = reset_closing,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(usb_storage, STORAGE_OPS);

// ---------------- the menu entry ----------------

static void draw_share(void)
{
    char status[STATUS_BYTES];
    status_text(status, sizeof(status));
    char text[TEXT_BYTES];
    snprintf(text, sizeof(text), "use the card?%s", status);
    aka_look_confirm("Let a computer", text); // the knob: yes, MX4: back
}

static bool share_event(const aka_event_key_t *key)
{
    if (key->key != AKA_KEY_ENC || key->action != AKA_KEY_PUSH) {
        return false;
    }
    (void)aka_ui_pop(); // first: the mode's screen goes on the menu
    const esp_err_t err = aka_mode_request(MODE_NAME);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mode request rc=%s", esp_err_to_name(err));
    }
    return true;
}

static const aka_screen_ops_t SHARE_OPS = {.on_event = share_event, .draw = draw_share};

AKA_SCREEN(usbshare, SHARE_OPS);
AKA_MENU_ITEM(MENU_TITLE, usbshare, MENU_ORDER);

// ---------------- the source picker ----------------

#if !CONFIG_AKA_USB_AUDIO
// The picker's "USB" is the sound card (mode "usb_dac", ticket 033), and it is
// switched on by CONFIG_AKA_USB_AVAILABLE, which is also this component's "the
// wiring allows it". Without the sound card the entry stays greyed out, as it
// was before (CMakeLists.txt wraps the call).
unsigned __real_aka_extra_port_sources(void);
unsigned __wrap_aka_extra_port_sources(void);

unsigned __wrap_aka_extra_port_sources(void)
{
    return __real_aka_extra_port_sources() & ~(1u << AKA_EXTRA_SOURCE_USB);
}
#endif

// ---------------- from other tasks ----------------

void aka_msc_screen_raise(void)
{
    const esp_err_t err = aka_ui_show(SCREEN);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "screen rc=%s", esp_err_to_name(err));
    }
}

void aka_msc_screen_show(bool on)
{
    aka_ui_status_set(AKA_ICON_USB, on);
    if (on) {
        aka_ui_status_set(AKA_ICON_SD, false); // the card is not the player's now
        aka_msc_screen_raise();
    } else {
        aka_ui_redraw(); // the screen closes itself
    }
}
