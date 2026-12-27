// The mode "usb_storage" on the board: the port of aka_msc_session.c, the
// registration with the mode manager, the events and the shutdown handler.
#include <stdatomic.h>
#include <string.h>

#include "aka_events.h"
#include "aka_library.h"
#include "aka_mode.h"
#include "aka_module.h"
#include "aka_msc_card.h"
#include "aka_msc_guard.h"
#include "aka_msc_screen.h"
#include "aka_msc_session.h"
#include "aka_msc_usb.h"
#include "aka_player.h"
#include "aka_sd.h"
#include "aka_shutdown.h"
#include "aka_ui.h"
#include "esp_event.h"
#include "esp_log.h"
#include "sdkconfig.h"

#define TAG AKA_MSC_TAG
#define MODE_NAME "usb_storage"
// After the screens, the library and the source picker's mode manager.
#define MODULE_PRIORITY 870
#define SHUTDOWN_PRIORITY 190 // after the audio, before the card is unmounted
#define INTERNAL_KB (CONFIG_AKA_USB_MSC_BUFFER_KB + 12) // and the task, TinyUSB
#define TOAST_NOT_EJECTED "Card not ejected"

static atomic_bool rescan_wanted;

// ---------------- the port ----------------

static void stop_player(void)
{
    const esp_err_t err = aka_player_stop();
    // ESP_ERR_INVALID_STATE: nothing was loaded.
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "player stop rc=%s", esp_err_to_name(err));
    }
}

static void release_card(void)
{
    // aka_sd_is_mounted() says false from here on (aka_msc_guard.c): a scan of
    // the library ends without writing its index.
    (void)aka_library_scan_wait();
    const esp_err_t err = aka_sd_unmount();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "unmount rc=%s", esp_err_to_name(err)); // unmounted all the same
    }
}

static void ejected(void)
{
    if (aka_mode_request(AKA_MODE_LOCAL) != ESP_OK) {
        ESP_LOGE(TAG, "cannot leave the mode after the eject");
    }
}

static esp_err_t start_usb(uint32_t sectors)
{
    return aka_msc_usb_start(sectors, ejected);
}

static void return_card(void)
{
    atomic_store(&rescan_wanted, true);
    const esp_err_t err = aka_sd_mount();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mount rc=%s", esp_err_to_name(err)); // the SD poll goes on trying
    }
}

static const aka_msc_port_t PORT = {
    .stop_player = stop_player,
    .release_card = release_card,
    .open_card = aka_msc_card_open,
    .close_card = aka_msc_card_close,
    .start_usb = start_usb,
    .stop_usb = aka_msc_usb_stop,
    .return_card = return_card,
    .show = aka_msc_screen_show,
};

// ---------------- the mode ----------------

static esp_err_t storage_start(void)
{
    return aka_msc_session_start(&PORT);
}

static esp_err_t storage_stop(void)
{
    return aka_msc_session_stop(&PORT);
}

AKA_MODE_STACK(MODE_NAME, storage_start, storage_stop,
               {.usb_otg = true, .ble_ok = true, .internal_kb = INTERNAL_KB});

// ---------------- events ----------------

static void show_not_ejected(void)
{
    if (aka_msc_guard_take_not_ejected()) {
        const esp_err_t err = aka_ui_toast(TOAST_NOT_EJECTED);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "toast rc=%s", esp_err_to_name(err));
        }
    }
}

// Registered after the library's handler, so that its own load is asked for
// first and the scan follows it.
static void on_mounted(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;
    show_not_ejected();
    if (atomic_exchange(&rescan_wanted, false)) {
        const esp_err_t err = aka_library_scan_start();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "rescan rc=%s", esp_err_to_name(err));
        }
    }
}

// The charging screen opens by itself when J2 brings power or the player stops:
// the drive's screen goes back on top of it. And the mode restored at boot may
// have started before there was a UI to show it on.
static void on_covered(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    const bool charging = id == AKA_EVENT_CHARGE_CHANGED
                          && ((const aka_event_charge_t *)data)->state == AKA_CHARGE_CHARGING;
    if (aka_msc_session_owns_card()
        && (charging || id == AKA_EVENT_PLAY_STOPPED || id == AKA_EVENT_MODE_CHANGED)) {
        aka_msc_screen_raise();
    }
}

static esp_err_t shutdown(void)
{
    if (!aka_msc_session_owns_card()) {
        return ESP_OK;
    }
    // The computer loses the drive; the write under way is finished first.
    const bool stopped = aka_msc_usb_stop();
    if (stopped) {
        aka_msc_card_close();
    }
    return stopped ? ESP_OK : ESP_ERR_TIMEOUT;
}

static esp_err_t init(void)
{
    static const struct {
        int32_t id;
        esp_event_handler_t handler;
    } HANDLERS[] = {
        {AKA_EVENT_SD_MOUNTED, on_mounted},
        {AKA_EVENT_CHARGE_CHANGED, on_covered},
        {AKA_EVENT_PLAY_STOPPED, on_covered},
        {AKA_EVENT_MODE_CHANGED, on_covered},
    };
    esp_err_t result = ESP_OK;
    for (size_t i = 0; i < sizeof(HANDLERS) / sizeof(HANDLERS[0]); i++) {
        const esp_err_t err =
            esp_event_handler_register(AKA_EVENT, HANDLERS[i].id, HANDLERS[i].handler, NULL);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "event handler rc=%s", esp_err_to_name(err));
            result = err;
        }
    }
    show_not_ejected(); // found by the mount at boot, before there was a UI
    return result;
}

AKA_MODULE(aka_usb_msc, init, MODULE_PRIORITY);
AKA_SHUTDOWN(aka_usb_msc, shutdown, SHUTDOWN_PRIORITY);
