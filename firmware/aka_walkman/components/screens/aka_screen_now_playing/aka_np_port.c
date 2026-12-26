// The now-playing screen on the board: the task that reads tags and covers and
// notices changes, the events, and the module that makes this the main screen.
#include <stdatomic.h>

#include "aka_events.h"
#include "aka_module.h"
#include "aka_np_priv.h"
#include "aka_player_report.h"
#include "aka_ui.h"
#include "esp_event.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// A feature: after the player, and after the boot splash, which stays on top of
// a screen that takes the first place while it is up.
#define MODULE_PRIORITY 310
// Below the UI, and on its core: audio never waits for it.
#define TASK_PRIORITY 2
#define TASK_CORE 0
#define TASK_STACK_BYTES (16 * 1024) // as for the library, which reads tags too
// How often the session is looked at while the screen is visible: a change that
// no event tells of, such as the position, is on the screen this much later.
#define TICK_MS 200

static const char *TAG = "now";

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t task;
static atomic_bool visible;

void aka_np_port_lock(void)
{
    taskENTER_CRITICAL(&lock);
}

void aka_np_port_unlock(void)
{
    taskEXIT_CRITICAL(&lock);
}

void aka_np_port_wake(void)
{
    if (task != NULL) {
        xTaskNotifyGive(task);
    }
}

void aka_np_port_visible(bool now_visible)
{
    atomic_store(&visible, now_visible);
    aka_np_port_wake();
}

// The player says which file it plays nowhere in its interface, and the screen
// needs it for the tags and the cover. So the linker sends the call that
// describes a track that starts to be heard through here (see CMakeLists.txt).
// It runs in the player task: it only notes the path.
__typeof__(aka_player_report_describe) __real_aka_player_report_describe;
__typeof__(aka_player_report_describe) __wrap_aka_player_report_describe;

void __wrap_aka_player_report_describe(aka_session_info_t *info, const aka_queue_entry_t *entry,
                                       const aka_session_info_t *given, const char *hint,
                                       const aka_codec_info_t *codec)
{
    __real_aka_player_report_describe(info, entry, given, hint, codec);
    // `given`: a byte source of another component, which is no file.
    aka_np_media_playing(given == NULL ? entry->path : NULL,
                         given == NULL ? entry->cue_track : 0);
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

static void screen_task(void *arg)
{
    (void)arg;
    for (;;) {
        aka_np_media_serve();
        if (atomic_load(&visible)) {
            redraw_if_changed();
        }
        const TickType_t wait =
            atomic_load(&visible) ? pdMS_TO_TICKS(TICK_MS) : portMAX_DELAY;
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
    case AKA_EVENT_SESSION_CHANGED:
        aka_ui_redraw();
        break;
    default:
        break;
    }
}

static esp_err_t now_init(void)
{
    if (xTaskCreatePinnedToCore(screen_task, "now", TASK_STACK_BYTES, NULL, TASK_PRIORITY, &task,
                                TASK_CORE) != pdPASS) {
        task = NULL;
        ESP_LOGE(TAG, "no task: no tags, covers or position updates");
    }
    const esp_err_t handler =
        esp_event_handler_register(AKA_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    if (handler != ESP_OK) {
        ESP_LOGE(TAG, "event handler rc=%s", esp_err_to_name(handler));
    }
    // The first real screen takes the place of "home".
    const esp_err_t shown = aka_ui_replace(AKA_NP_SCREEN);
    if (shown != ESP_OK) {
        ESP_LOGE(TAG, "not shown rc=%s", esp_err_to_name(shown));
        return shown;
    }
    return task != NULL ? handler : ESP_ERR_NO_MEM;
}

AKA_MODULE(aka_screen_now_playing, now_init, MODULE_PRIORITY);
