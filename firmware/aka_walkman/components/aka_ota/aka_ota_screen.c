// The screen behind the main menu entry "Update". The install starts on a push
// of the knob, so that coming back to the screen never starts one by itself.
// While it runs, the progress screen lies on top.
#include <stdio.h>

#include "aka_events.h"
#include "aka_look.h"
#include "aka_ota_app.h"
#include "aka_ota_files.h"
#include "aka_ui.h"
#include "esp_app_desc.h"

#define MENU_ORDER 80
#define TEXT_BYTES 160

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

// What is on the card, the version that runs and how the last install failed.
static void draw(void)
{
    const aka_ota_result_t last = aka_ota_app_last_result();
    const bool failed = last != AKA_OTA_NO_FILE && last != AKA_OTA_OK;
    char text[TEXT_BYTES];
    snprintf(text, sizeof(text), "%s - now %s%s%s",
             file_found ? "File found - Push knob to install"
                        : "No update file - /update on the card",
             esp_app_get_description()->version, failed ? " - " : "",
             failed ? aka_ota_result_text(last) : "");
    aka_look_notice(AKA_LOOK_ICON_UPDATE, "Update", text);
}

static const aka_screen_ops_t UPDATE_OPS = {
    .on_enter = on_enter,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(update, UPDATE_OPS);
AKA_MENU_ITEM("Update", update, MENU_ORDER);
