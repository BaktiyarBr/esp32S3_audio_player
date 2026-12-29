// The component on the board: its task and what it listens to.
#include <stdatomic.h>

#include "aka_events.h"
#include "aka_module.h"
#include "aka_player.h"
#include "aka_sd.h"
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
#include "spk_hooks.h"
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
// After aka_settings has resumed (850), before the console takes commands (900).
#define BOOTED_PRIORITY 860
#define SHUTDOWN_PRIORITY 40 // saves before the player fades out

#define SAVE_TIMEOUT_MS 2000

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
static bool running; // the task is there

static SemaphoreHandle_t locks[SPK_LOCK_COUNT];
static StaticSemaphore_t lock_memory[SPK_LOCK_COUNT];
static QueueHandle_t queue;
static SemaphoreHandle_t saved;
static StaticSemaphore_t saved_memory;
static atomic_bool save_wanted; // for power-off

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

void spk_port_do(spk_do_t act)
{
    post(MSG_DO, act);
}

void aka_spoken_scan(void)
{
    post(MSG_SCAN, SPK_DO_NOTHING);
}

// An item holds a whole path: too much for the UI task's stack.
esp_err_t aka_spoken_play(size_t index)
{
    aka_spoken_item_t *item = spk_port_alloc(sizeof(*item));
    if (item == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t err = aka_spoken_item(index, item) ? aka_player_play(item->path)
                                                       : ESP_ERR_NOT_FOUND;
    spk_port_free(item);
    return err;
}

// ---------------- events ----------------

// Runs in the event loop task: it must not wait for the player.
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    switch (id) {
    case AKA_EVENT_KEY: spk_hooks_key(data); break;
    case AKA_EVENT_PLAY_STARTED:
    case AKA_EVENT_PLAY_PAUSED:
    case AKA_EVENT_PLAY_STOPPED:
    case AKA_EVENT_PLAY_TRACK_CHANGED: post(MSG_WAKE, SPK_DO_NOTHING); break;
    default: break;
    }
}

// ---------------- the task ----------------

// Also called between the folders of a scan.
static void tick(void)
{
    if (atomic_exchange(&save_wanted, false)) {
        spk_engine_save();
        xSemaphoreGive(saved);
    }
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
                spk_hooks_act(msg.act);
            }
        }
        tick();
    }
}

// Runs on the small stack of the shutdown task: the writing is done by ours.
static esp_err_t spoken_shutdown(void)
{
    if (!running) {
        return ESP_OK;
    }
    atomic_store(&save_wanted, true);
    post(MSG_WAKE, SPK_DO_NOTHING);
    return xSemaphoreTake(saved, pdMS_TO_TICKS(SAVE_TIMEOUT_MS)) == pdTRUE ? ESP_OK
                                                                           : ESP_ERR_TIMEOUT;
}

static esp_err_t spoken_init(void)
{
    spk_engine_init(AKA_SD_MOUNT_POINT);
    spk_engine_hold();
    saved = xSemaphoreCreateBinaryStatic(&saved_memory);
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
    running = true;
    return esp_event_handler_register(AKA_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
}

static esp_err_t booted_init(void)
{
    spk_engine_release();
    return ESP_OK;
}

AKA_MODULE(aka_spoken, spoken_init, MODULE_PRIORITY);
AKA_MODULE(aka_spoken_booted, booted_init, BOOTED_PRIORITY);
AKA_SHUTDOWN(aka_spoken, spoken_shutdown, SHUTDOWN_PRIORITY);
