// What the display says while the computer has the card, and the menu entry
// that starts it. Every key is taken while the card is away: there is nothing
// to browse or to play. The button of the source picker still works, which is
// how one gets back without the computer.
#include "aka_extra_priv.h"
#include "aka_mode.h"
#include "aka_msc_screen.h"
#include "aka_msc_session.h"
#include "aka_msc_usb.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"
#include "sdkconfig.h"

#define SCREEN "usb_storage"
#define MODE_NAME "usb_storage"
#define TITLE "USB STORAGE"
#define MENU_TITLE "USB storage"
#define MENU_ORDER 55 // below "Sources"
#define HEADER_Y 8
#define FIRST_ROW_Y 16
#define ROWS 4

static const char *TAG = AKA_MSC_TAG;

static bool closing; // the UI task's: a pop is on its way

static void draw_lines(const char *const lines[ROWS])
{
    aka_ui_status_bar();
    aka_ui_header(HEADER_Y, TITLE, NULL);
    for (int i = 0; i < ROWS; i++) {
        aka_lcd_text(0, FIRST_ROW_Y + i * AKA_UI_ROW_PIXELS, AKA_LCD_FONT_6X8, lines[i]);
    }
}

static void draw(void)
{
    // 14 characters a row.
    static const char *const WAITING[ROWS] = {"Plug charge", "port into a", "computer.",
                                              "SRC: go back"};
    static const char *const CONNECTED[ROWS] = {"Eject it on", "the computer,", "or press SRC",
                                                "and Local SD."};
    draw_lines(aka_msc_usb_connected() ? CONNECTED : WAITING);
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
    static const char *const ASK[ROWS] = {"Let a computer", "use the card?", "Knob: yes",
                                          "MX4: back"};
    draw_lines(ASK);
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
