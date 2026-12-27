// The screen behind the main menu entry "Update". The install starts on a push
// of the knob, so that coming back to the screen never starts one by itself.
// While it runs, the progress screen lies on top.
#include "aka_events.h"
#include "aka_ota_app.h"
#include "aka_ota_files.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_app_desc.h"

#define MENU_ORDER 80
#define ROW(n) (AKA_UI_ROW_PIXELS * (n))

// Looked at when the screen opens, not on every draw: the card may be busy.
static bool file_found;

static void on_enter(void)
{
    file_found = aka_ota_files_present(AKA_OTA_UPDATE_DIR);
}

static bool on_event(const aka_event_key_t *key)
{
    if (key->key != AKA_KEY_ENC || key->action != AKA_KEY_PUSH) {
        return false;
    }
    on_enter(); // the card may have changed
    if (file_found) {
        aka_ota_app_start_from_menu();
    }
    aka_ui_redraw();
    return true;
}

static void draw(void)
{
    aka_ui_header(0, "UPDATE", NULL);
    aka_lcd_text(0, ROW(1), AKA_LCD_FONT_4X6, "now ");
    aka_lcd_text(16, ROW(1), AKA_LCD_FONT_4X6, esp_app_get_description()->version);
    if (file_found) {
        aka_lcd_text(0, ROW(2), AKA_LCD_FONT_6X8, "File found");
        aka_lcd_text(0, ROW(3), AKA_LCD_FONT_6X8, "Push knob to");
        aka_lcd_text(0, ROW(4), AKA_LCD_FONT_6X8, "install");
    } else {
        aka_lcd_text(0, ROW(2), AKA_LCD_FONT_6X8, "No update file");
        aka_lcd_text(0, ROW(3), AKA_LCD_FONT_4X6, "/update on the card");
    }
    const aka_ota_result_t last = aka_ota_app_last_result();
    if (last != AKA_OTA_NO_FILE && last != AKA_OTA_OK) {
        aka_lcd_text(0, ROW(5), AKA_LCD_FONT_4X6, aka_ota_result_text(last));
    }
}

static const aka_screen_ops_t UPDATE_OPS = {
    .on_enter = on_enter,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(update, UPDATE_OPS);
AKA_MENU_ITEM("Update", update, MENU_ORDER);
