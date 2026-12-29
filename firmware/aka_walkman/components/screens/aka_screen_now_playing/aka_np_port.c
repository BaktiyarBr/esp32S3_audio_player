// The now-playing screen on the board: the task that reads tags and covers, the
// one that notices changes, the events, and the module that makes this the main
// screen.
#include <stdatomic.h>

#include "aka_ble.h"
#include "aka_events.h"
#include "aka_module.h"
#include "aka_np_priv.h"
#include "aka_player_report.h"
#include "aka_ui.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "sdkconfig.h"

// A feature: after the player, and after the boot splash, which stays on top of
// a screen that takes the first place while it is up.
#define MODULE_PRIORITY 310
// Both below the UI, and on its core: audio never waits for them. Reading a
// large cover takes a while, so the position has a task of its own.
#define TASK_PRIORITY 2
#define TASK_CORE 0
#define READER_STACK_BYTES (16 * 1024) // as for the library, which reads tags too
#define TICKER_STACK_BYTES 4096
// How often the session is looked at while the screen is visible: a change that
// no event tells of, such as the position, is on the screen this much later.
#define TICK_MS 200

static const char *TAG = "now";

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t reader;
static TaskHandle_t ticker;
static atomic_bool visible;

void aka_np_port_lock(void)
{
    taskENTER_CRITICAL(&lock);
}

void aka_np_port_unlock(void)
{
    taskEXIT_CRITICAL(&lock);
}

// Before the reader exists there is nobody to wake; it looks when it starts.
void aka_np_port_wake(void)
{
    if (reader != NULL) {
        xTaskNotifyGive(reader);
    }
}

void aka_np_port_visible(bool now_visible)
{
    atomic_store(&visible, now_visible);
    if (ticker != NULL) {
        xTaskNotifyGive(ticker);
    }
}

bool aka_np_port_bluetooth_on(void)
{
#if CONFIG_AKA_BLE
    return aka_ble_state() != AKA_BLE_OFF;
#else
    return false;
#endif
}

// TEMPORARY (ticket 023), until aka_player either has a public call for the
// path of the current track or publishes the tags and cover in its session
// itself. Then this wrapper, its link option in CMakeLists.txt and the private
// include of aka_player there go away.
//
// The player says which file it plays nowhere in its interface, and the screen
// needs it for the tags and the cover. So the linker sends the call that
// describes a track that starts to be heard through here.
// It runs in the player task: it only notes the path, without reading the card,
// waiting or allocating.
__typeof__(aka_player_report_describe) __real_aka_player_report_describe;
__typeof__(aka_player_report_describe) __wrap_aka_player_report_describe;

void __wrap_aka_player_report_describe(aka_session_info_t *info, const aka_queue_entry_t *entry,
                                       const aka_session_info_t *given, const char *hint,
                                       const aka_codec_info_t *codec)
{
    __real_aka_player_report_describe(info, entry, given, hint, codec);
    // `given`: a byte source of another component, which is no file.
    aka_np_media_playing(given == NULL ? entry->path : NULL, given == NULL ? entry->cue_track : 0);
}

static void redraw_if_changed(void)
{
    static aka_np_view_t view; // of this task
    static uint32_t drawn;
    aka_np_view_gather(&view);
    const uint32_t signature = aka_np_view_signature(&view);
    if (signature != drawn) {
        drawn = signature;
        aka_ui_redraw();
    }
}

static void reader_task(void *arg)
{
    (void)arg;
    for (;;) {
        aka_np_media_serve();
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

static void ticker_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (atomic_load(&visible)) {
            redraw_if_changed();
        }
        const TickType_t wait = atomic_load(&visible) ? pdMS_TO_TICKS(TICK_MS) : portMAX_DELAY;
        (void)ulTaskNotifyTake(pdTRUE, wait);
    }
}

// Shown at once, not at the next tick.
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;
    switch (id) {
    case AKA_EVENT_PLAY_STARTED:
    case AKA_EVENT_PLAY_PAUSED:
    case AKA_EVENT_PLAY_STOPPED:
    case AKA_EVENT_PLAY_TRACK_CHANGED:
    case AKA_EVENT_SESSION_CHANGED: aka_ui_redraw(); break;
    default: break;
    }
}

// NULL if there is no memory for it. The stack is in PSRAM: neither task is in
// a hurry, and neither writes flash.
static TaskHandle_t start_task(TaskFunction_t run, const char *name, uint32_t stack_bytes)
{
    TaskHandle_t started = NULL;
    if (xTaskCreatePinnedToCoreWithCaps(run, name, stack_bytes, NULL, TASK_PRIORITY, &started,
                                        TASK_CORE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        != pdPASS) {
        ESP_LOGE(TAG, "no task %s", name);
        return NULL;
    }
    return started;
}

static esp_err_t now_init(void)
{
    reader = start_task(reader_task, "now_tags", READER_STACK_BYTES);
    ticker = start_task(ticker_task, "now", TICKER_STACK_BYTES);
    const esp_err_t handler = esp_event_handler_register(AKA_EVENT, ESP_EVENT_ANY_ID, on_event,
                                                         NULL);
    if (handler != ESP_OK) {
        ESP_LOGE(TAG, "event handler rc=%s", esp_err_to_name(handler));
    }
    // The first real screen takes the place of "home".
    const esp_err_t shown = aka_ui_replace(AKA_NP_SCREEN);
    if (shown != ESP_OK) {
        ESP_LOGE(TAG, "not shown rc=%s", esp_err_to_name(shown));
        return shown;
    }
    return reader != NULL && ticker != NULL ? handler : ESP_ERR_NO_MEM;
}

AKA_MODULE(aka_screen_now_playing, now_init, MODULE_PRIORITY);
