// The mode "usb_storage" on the board: the port of aka_msc_session.c, the
// registration with the mode manager, the events and the shutdown handler.
#include <fcntl.h>
#include <stdatomic.h>
#include <string.h>
#include <sys/select.h>
#include <sys/stat.h>

#include "aka_events.h"
#include "aka_library.h"
#include "aka_mode.h"
#include "aka_module.h"
#include "aka_msc_card.h"
#include "aka_msc_guard.h"
#include "aka_msc_screen.h"
#include "aka_msc_session.h"
#include "aka_msc_usb.h"
#include "aka_msc_writers.h"
#include "aka_player.h"
#include "aka_sd.h"
#include "aka_shutdown.h"
#include "aka_ui.h"
#include "esp_event.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define TAG AKA_MSC_TAG
#define MODE_NAME "usb_storage"
// After the screens, the library and the source picker's mode manager.
#define MODULE_PRIORITY 870
#define SHUTDOWN_PRIORITY 190 // after the audio, before the card is unmounted
#define INTERNAL_KB (CONFIG_AKA_USB_MSC_BUFFER_KB + 12) // and the task, TinyUSB
#define TOAST_NOT_EJECTED "Card not ejected"
#define RETRY_MS 1000
#define RETRY_PRIORITY 2
// Well over the 200 ms tick of aka_spoken, which saves a position after the
// player has stopped, and over the time it takes to read one folder of a scan
// that delays that tick.
#define WRITERS_QUIET_MS 1000
#define WRITERS_TIMEOUT_MS 5000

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

// As aka_sd_unmount() looks for what it has to flush: VFS keeps no list.
static bool file_open_for_writing(void)
{
    for (int fd = 0; fd < FD_SETSIZE; fd++) {
        struct stat info;
        const int flags = fstat(fd, &info) == 0 && S_ISREG(info.st_mode) ? fcntl(fd, F_GETFL) : -1;
        if (flags >= 0 && (flags & O_ACCMODE) != O_RDONLY) {
            return true;
        }
    }
    return false;
}

static void sleep_ms(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static esp_err_t release_card(void)
{
    // aka_sd_is_mounted() says false from here on (aka_msc_guard.c): a scan of
    // the library ends without writing its index.
    (void)aka_library_scan_wait();
    if (!aka_msc_writers_wait(file_open_for_writing, sleep_ms, WRITERS_QUIET_MS,
                              WRITERS_TIMEOUT_MS)) {
        return ESP_ERR_TIMEOUT;
    }
    const esp_err_t err = aka_sd_unmount();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "unmount rc=%s", esp_err_to_name(err)); // unmounted all the same
    }
    return ESP_OK;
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

static void rescan(void)
{
    const esp_err_t err = aka_library_scan_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "rescan rc=%s", esp_err_to_name(err));
    }
}

static void return_card(void)
{
    if (aka_sd_is_mounted()) { // it never left: no mount event will come
        rescan();
        return;
    }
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

// The mode manager never runs start and stop at once. These only guard them
// against the task that tries a failed stop again.
static StaticSemaphore_t turn_memory;
static SemaphoreHandle_t turn;
static bool stop_owed; // under `turn`: a stop timed out, no start has worked since
static bool retrying;  // under `turn`: retry_task is there

// A USB task that did not end in time ends later, but the mode manager is in
// "local" by then and will not call stop again: without this the player would
// stay without its card until a reboot.
static void retry_task(void *arg)
{
    (void)arg;
    bool done = false;
    while (!done) {
        vTaskDelay(pdMS_TO_TICKS(RETRY_MS));
        (void)xSemaphoreTake(turn, portMAX_DELAY);
        stop_owed = stop_owed && aka_msc_session_stop(&PORT) != ESP_OK;
        done = !stop_owed;
        retrying = !done;
        (void)xSemaphoreGive(turn);
    }
    vTaskDelete(NULL);
}

static esp_err_t storage_start(void)
{
    if (turn == NULL) {
        turn = xSemaphoreCreateMutexStatic(&turn_memory);
    }
    (void)xSemaphoreTake(turn, portMAX_DELAY);
    const esp_err_t err = aka_msc_session_start(&PORT);
    // A start that failed leaves what is stuck to the retry.
    stop_owed = stop_owed && err != ESP_OK;
    (void)xSemaphoreGive(turn);
    return err;
}

static esp_err_t storage_stop(void)
{
    if (turn == NULL) {
        return ESP_OK; // never started
    }
    (void)xSemaphoreTake(turn, portMAX_DELAY);
    const esp_err_t err = aka_msc_session_stop(&PORT);
    stop_owed = err == ESP_ERR_TIMEOUT;
    if (stop_owed && !retrying) {
        retrying = xTaskCreate(retry_task, "usb_retry", AKA_MODE_STACK_BYTES, NULL, RETRY_PRIORITY,
                               NULL)
                   == pdPASS;
        if (!retrying) {
            ESP_LOGE(TAG, "no retry: enter USB storage again, or restart");
        }
    }
    (void)xSemaphoreGive(turn);
    return err;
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
        rescan();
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
        const esp_err_t err = esp_event_handler_register(AKA_EVENT, HANDLERS[i].id,
                                                         HANDLERS[i].handler, NULL);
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
