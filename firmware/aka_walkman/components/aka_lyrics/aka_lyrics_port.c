// The lyrics task on the board, its lock, and the events that wake it.
#include "aka_events.h"
#include "aka_lyrics_priv.h"
#include "aka_module.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

// A feature: after the player and the UI.
#define MODULE_PRIORITY 320
// Below the UI, and on its core: audio never waits for it.
#define TASK_PRIORITY 2
#define TASK_CORE 0
// In PSRAM, to spare internal memory: the task reads the card and never writes
// flash, which a task with its stack there must not do.
#define TASK_STACK_BYTES (8 * 1024)
#define US_PER_MS 1000

static SemaphoreHandle_t mutex;
static StaticSemaphore_t mutex_memory;
static TaskHandle_t task;

// Before any module runs: a screen may look first.
__attribute__((constructor)) static void create_lock(void)
{
    mutex = xSemaphoreCreateMutexStatic(&mutex_memory);
}

void aka_lyrics_port_lock(void)
{
    xSemaphoreTake(mutex, portMAX_DELAY);
}

void aka_lyrics_port_unlock(void)
{
    xSemaphoreGive(mutex);
}

// Before the task exists there is nobody to wake; it looks when it starts.
void aka_lyrics_port_wake(void)
{
    if (task != NULL) {
        xTaskNotifyGive(task);
    }
}

void aka_lyrics_port_sleep(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

static void lyrics_task(void *arg)
{
    (void)arg;
    for (;;) {
        const uint32_t wait_ms = aka_lyrics_step(now_ms());
        const TickType_t ticks = wait_ms == AKA_LYRICS_WAIT_FOREVER ? portMAX_DELAY
                                                                    : pdMS_TO_TICKS(wait_ms);
        (void)ulTaskNotifyTake(pdTRUE, ticks);
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;
    switch (id) {
    case AKA_EVENT_PLAY_TRACK_CHANGED: aka_lyrics_changed(true); break;
    case AKA_EVENT_PLAY_STARTED:
    case AKA_EVENT_PLAY_STOPPED:
    case AKA_EVENT_SESSION_CHANGED: aka_lyrics_changed(false); break;
    default: break;
    }
}

static esp_err_t lyrics_init(void)
{
    const esp_err_t ready = aka_lyrics_service_init();
    if (ready != ESP_OK) {
        return ready;
    }
    if (xTaskCreatePinnedToCoreWithCaps(lyrics_task, AKA_LYRICS_TAG, TASK_STACK_BYTES, NULL,
                                        TASK_PRIORITY, &task, TASK_CORE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        != pdPASS) {
        task = NULL;
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t err = esp_event_handler_register(AKA_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(AKA_LYRICS_TAG, "event handler rc=%s", esp_err_to_name(err));
    }
    return err;
}

AKA_MODULE(aka_lyrics, lyrics_init, MODULE_PRIORITY);
