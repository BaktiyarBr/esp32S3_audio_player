// The component on the board: its task, what it listens to, and the two places
// where it hooks into other components at link time.
//
// TEMPORARY (ticket 048), both with a follow-up for the component concerned:
// - --wrap=aka_player_report_describe: aka_player has no public way to learn the
//   path of the file that is heard.
// - --wrap=aka_session_cmd: there is no way for a component to say what "next"
//   and "previous" mean for what plays.
#include <string.h>

#include "aka_events.h"
#include "aka_module.h"
#include "aka_player.h"
#include "aka_player_report.h"
#include "aka_sd.h"
#include "aka_session.h"
#include "aka_shutdown.h"
#include "aka_spoken.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "spk_engine.h"
#include "spk_keys.h"
#include "spk_library.h"
#include "spk_port.h"

// Core 0, below the UI: it only watches and writes to the card.
#define TASK_PRIORITY 2
#define TASK_CORE 0
#define TASK_STACK_BYTES (8 * 1024) // in PSRAM; the task never writes the flash
#define TICK_MS 200
#define QUEUE_LENGTH 8
#define MODULE_PRIORITY 310
#define SHUTDOWN_PRIORITY 40 // saves before the player fades out

typedef enum {
    MSG_WAKE,
    MSG_SCAN,
    MSG_DO,
} msg_type_t;

typedef struct {
    msg_type_t type;
    spk_do_t act;
} msg_t;

static const char *TAG = "spoken";

static SemaphoreHandle_t locks[SPK_LOCK_COUNT];
static StaticSemaphore_t lock_memory[SPK_LOCK_COUNT];
static QueueHandle_t queue;
static spk_keys_t keys; // behind SPK_LOCK_TOLD

__attribute__((constructor)) static void create_locks(void)
{
    for (int i = 0; i < SPK_LOCK_COUNT; i++) {
        locks[i] = xSemaphoreCreateMutexStatic(&lock_memory[i]);
    }
}

void spk_port_lock(spk_lock_t lock)
{
    xSemaphoreTake(locks[lock], portMAX_DELAY);
}

void spk_port_unlock(spk_lock_t lock)
{
    xSemaphoreGive(locks[lock]);
}

void *spk_port_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void spk_port_free(void *memory)
{
    heap_caps_free(memory);
}

int64_t spk_port_now_us(void)
{
    return esp_timer_get_time();
}

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void post(msg_type_t type, spk_do_t act)
{
    const msg_t msg = {.type = type, .act = act};
    // A lost wake-up costs one tick; a lost key is pressed again.
    if (queue != NULL && xQueueSend(queue, &msg, 0) != pdTRUE && type != MSG_WAKE) {
        ESP_LOGW(TAG, "busy, request dropped");
    }
}

void aka_spoken_scan(void)
{
    post(MSG_SCAN, SPK_DO_NOTHING);
}

esp_err_t aka_spoken_play(size_t index)
{
    aka_spoken_item_t item;
    return aka_spoken_item(index, &item) ? aka_player_play(item.path) : ESP_ERR_NOT_FOUND;
}

// ---------------- the player's track changes ----------------

void __real_aka_player_report_describe(aka_session_info_t *info, const aka_queue_entry_t *entry,
                                       const aka_session_info_t *given, const char *hint,
                                       const aka_codec_info_t *codec);

// Runs in the player task.
void __wrap_aka_player_report_describe(aka_session_info_t *info, const aka_queue_entry_t *entry,
                                       const aka_session_info_t *given, const char *hint,
                                       const aka_codec_info_t *codec)
{
    __real_aka_player_report_describe(info, entry, given, hint, codec);
    if (given == NULL) {
        spk_engine_told(entry->path, entry->start_ms, entry->end_ms);
    } else {
        spk_engine_told("", 0, 0); // a stream: no file
    }
}

// ---------------- the keys ----------------

esp_err_t __real_aka_session_cmd(aka_session_cmd_t cmd, int32_t value);

// Runs in the task that sends the command.
esp_err_t __wrap_aka_session_cmd(aka_session_cmd_t cmd, int32_t value)
{
    aka_session_info_t info;
    const bool step = cmd == AKA_SESSION_CMD_NEXT || cmd == AKA_SESSION_CMD_PREV;
    if (!step || !aka_spoken_active() || aka_session_info(&info) != ESP_OK
        || strcmp(info.source, "local") != 0) {
        return __real_aka_session_cmd(cmd, value);
    }
    spk_do_t act;
    spk_port_lock(SPK_LOCK_TOLD);
    keys = spk_keys_command(keys, cmd == AKA_SESSION_CMD_NEXT, now_ms(), &act);
    spk_port_unlock(SPK_LOCK_TOLD);
    if (act != SPK_DO_NOTHING) {
        post(MSG_DO, act);
    }
    return ESP_OK;
}

// Runs in the event loop task: it must not wait for the player.
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    switch (id) {
    case AKA_EVENT_KEY: {
        spk_do_t act;
        spk_port_lock(SPK_LOCK_TOLD);
        keys = spk_keys_event(keys, data, now_ms(), &act);
        spk_port_unlock(SPK_LOCK_TOLD);
        if (act != SPK_DO_NOTHING) {
            post(MSG_DO, act);
        }
        break;
    }
    case AKA_EVENT_PLAY_STARTED:
    case AKA_EVENT_PLAY_PAUSED:
    case AKA_EVENT_PLAY_STOPPED:
    case AKA_EVENT_PLAY_TRACK_CHANGED:
        post(MSG_WAKE, SPK_DO_NOTHING);
        break;
    default:
        break;
    }
}

// ---------------- the task ----------------

static void act_on(spk_do_t act)
{
    esp_err_t err = ESP_OK;
    switch (act) {
    case SPK_DO_BACK: err = aka_spoken_skip(-AKA_SPOKEN_SKIP_BACK_S); break;
    case SPK_DO_FORWARD: err = aka_spoken_skip(AKA_SPOKEN_SKIP_FORWARD_S); break;
    case SPK_DO_CHAPTER_PREV: err = aka_spoken_chapter_step(-1); break;
    case SPK_DO_CHAPTER_NEXT: err = aka_spoken_chapter_step(1); break;
    default: break;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "key rc=%s", esp_err_to_name(err));
    }
}

static void tick(void)
{
    spk_engine_tick(now_ms());
}

static void spoken_task(void *arg)
{
    (void)arg;
    for (;;) {
        msg_t msg;
        if (xQueueReceive(queue, &msg, pdMS_TO_TICKS(TICK_MS)) == pdTRUE) {
            if (msg.type == MSG_SCAN && aka_sd_is_mounted()) {
                spk_library_scan(spk_engine_root(), tick);
            } else if (msg.type == MSG_DO) {
                act_on(msg.act);
            }
        }
        tick();
    }
}

static esp_err_t spoken_shutdown(void)
{
    if (queue != NULL) {
        spk_engine_save();
    }
    return ESP_OK;
}

static esp_err_t spoken_init(void)
{
    spk_engine_init(AKA_SD_MOUNT_POINT);
    queue = xQueueCreate(QUEUE_LENGTH, sizeof(msg_t));
    if (queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreatePinnedToCoreWithCaps(spoken_task, "spoken", TASK_STACK_BYTES, NULL,
                                        TASK_PRIORITY, NULL, TASK_CORE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return esp_event_handler_register(AKA_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
}

AKA_MODULE(aka_spoken, spoken_init, MODULE_PRIORITY);
AKA_SHUTDOWN(aka_spoken, spoken_shutdown, SHUTDOWN_PRIORITY);
