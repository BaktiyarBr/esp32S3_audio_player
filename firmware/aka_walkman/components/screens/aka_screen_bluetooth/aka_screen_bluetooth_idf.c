// What Bluetooth reports becomes pictures: the status icon, the passkey screen
// and the update progress. Runs in the event loop task, so it only calls what
// does not wait.
#include "aka_ble.h"
#include "aka_events.h"
#include "aka_module.h"
#include "aka_screen_bluetooth_priv.h"
#include "aka_screen_extra.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "esp_event.h"
#include "esp_log.h"

#define SCREEN_PRIORITY 300 // features
#define UPDATE_FAILED_CODE "E03"

static const char *TAG = AKA_BLE_SETTING;

static bool update_shown; // the event loop task's

// A lost message is logged by the UI.
static void show_update(const aka_ble_event_update_t *update)
{
    switch (update->step) {
    case AKA_BLE_UPDATE_RECEIVING:
        update_shown = true;
        (void)aka_ui_progress(update->percent, "Receiving");
        break;
    case AKA_BLE_UPDATE_INSTALLING:
        update_shown = true;
        (void)aka_ui_progress(update->percent, "Installing");
        break;
    case AKA_BLE_UPDATE_RESTARTING:
        update_shown = true;
        (void)aka_ui_progress(update->percent, "Restarting");
        break;
    case AKA_BLE_UPDATE_FAILED:
        // Nothing was shown for an image that was refused at once.
        if (update_shown) {
            update_shown = false;
            (void)aka_ui_error(UPDATE_FAILED_CODE);
        }
        break;
    }
}

static void end_pairing(const aka_ble_event_pairing_t *pairing)
{
    if (aka_screen_bluetooth_passkey_shown()) {
        (void)aka_ui_pop();
    }
    (void)aka_ui_toast(pairing->paired ? "Paired" : "Pairing failed");
}

static void on_ble(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    switch ((aka_ble_event_id_t)id) {
    case AKA_BLE_EVENT_STATE:
        aka_ui_status_set(AKA_ICON_BLUETOOTH, aka_ble_state() != AKA_BLE_OFF);
        break;
    case AKA_BLE_EVENT_PASSKEY:
        (void)aka_ui_show("bt_pair");
        break;
    case AKA_BLE_EVENT_PAIRING_ENDED:
        end_pairing(data);
        break;
    case AKA_BLE_EVENT_UPDATE:
        show_update(data);
        break;
    case AKA_BLE_EVENT_START_FAILED:
        (void)aka_ui_toast("Bluetooth failed");
        break;
    case AKA_BLE_EVENT_BONDS:
        break;
    }
    aka_ui_redraw();
}

static esp_err_t screen_init(void)
{
    const esp_err_t err =
        esp_event_handler_register(AKA_BLE_EVENT, ESP_EVENT_ANY_ID, on_ble, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "event handler rc=%s", esp_err_to_name(err));
    }
    return err;
}

AKA_MODULE(aka_screen_bluetooth, screen_init, SCREEN_PRIORITY);
