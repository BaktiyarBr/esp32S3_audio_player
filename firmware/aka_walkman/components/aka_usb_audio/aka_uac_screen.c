// The screen of the mode. It takes the transport and volume keys, which do
// nothing here; MX4 goes back to the menus and the button of the source picker
// leaves the mode.
#include <stdio.h>
#include <string.h>

#include "aka_uac_flow.h"
#include "aka_uac_screen.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

#define TAG "usb"
#define SCREEN "usbdac"
#define TITLE "USB DAC"
#define HEADER_Y 8
#define FIRST_ROW_Y 16
#define ROW_CHARS 24 // 14 fit the display

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static aka_uac_view_t shown; // under `lock`

static void row(int index, const char *text)
{
    aka_lcd_text(0, FIRST_ROW_Y + index * AKA_UI_ROW_PIXELS, AKA_LCD_FONT_6X8, text);
}

static void stream_row(const aka_uac_view_t *view, char *out, size_t size)
{
    char rate[8];
    aka_uac_rate_text(view->format.rate, rate, sizeof(rate));
    if (!view->connected) {
        snprintf(out, size, "No host");
    } else if (view->format.rate == 0) {
        snprintf(out, size, "Waiting");
    } else {
        // "176.4kHz 16bit": 14 characters.
        snprintf(out, size, "%skHz %ubit", rate, (unsigned)view->format.bits);
    }
}

static void draw(void)
{
    portENTER_CRITICAL(&lock);
    const aka_uac_view_t view = shown;
    portEXIT_CRITICAL(&lock);
    char text[ROW_CHARS];
    aka_ui_status_bar();
    aka_ui_header(HEADER_Y, TITLE, NULL);
    stream_row(&view, text, sizeof(text));
    row(0, text);
    if (view.format.rate != 0 && !view.format.on && view.connected) {
        row(1, "not possible"); // 24 bit above 96 kHz
    } else if (view.mute) {
        row(1, "Muted");
    } else {
        snprintf(text, sizeof(text), "Host %d dB", view.volume / 256);
        row(1, text);
    }
    snprintf(text, sizeof(text), "Max volume %d", view.max_volume);
    row(2, text);
    row(3, "SRC: go back");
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
