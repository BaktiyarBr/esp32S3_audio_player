// The player on the board: its task, the way commands reach it, and what
// aka_player_port.h asks for.
#include "aka_module.h"
#include "aka_player_port.h"
#include "aka_shutdown.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

// On the audio core, below the feed task and above everything else there.
#define TASK_CORE 1
#define TASK_PRIORITY 6
#define TASK_STACK_BYTES (32 * 1024) // the hungrier decoders
#define MODULE_PRIORITY 210          // services: after the audio engine
#define SHUTDOWN_PRIORITY 90         // fade out before the audio engine stops
#define POST_TIMEOUT_MS 20
#define US_PER_MS 1000

static SemaphoreHandle_t locks[AKA_PLAYER_LOCK_COUNT];
static StaticSemaphore_t lock_memory[AKA_PLAYER_LOCK_COUNT];
static TaskHandle_t task;
static SemaphoreHandle_t callers; // one command at a time
static SemaphoreHandle_t wake;
static SemaphoreHandle_t done;
static const aka_player_cmd_t *request;
static esp_err_t request_result;

// Before any module runs: another component may register a session early.
__attribute__((constructor)) static void create_locks(void)
{
    for (int i = 0; i < AKA_PLAYER_LOCK_COUNT; i++) {
        locks[i] = xSemaphoreCreateMutexStatic(&lock_memory[i]);
    }
}

void aka_player_port_lock(aka_player_lock_t lock)
{
    xSemaphoreTake(locks[lock], portMAX_DELAY);
}

void aka_player_port_unlock(aka_player_lock_t lock)
{
    xSemaphoreGive(locks[lock]);
}

void *aka_player_port_alloc(size_t bytes)
{
    return heap_caps_malloc_prefer(bytes, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                   MALLOC_CAP_DEFAULT);
}

void aka_player_port_free(void *memory)
{
    heap_caps_free(memory);
}

uint32_t aka_player_port_random(void)
{
    return esp_random();
}

uint32_t aka_player_port_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

void aka_player_port_post(aka_event_id_t id, const void *payload, size_t size)
{
    // Not for long: the event loop may be the one waiting for the player.
    const esp_err_t err = esp_event_post(AKA_EVENT, id, payload, size,
                                         pdMS_TO_TICKS(POST_TIMEOUT_MS));
    if (err != ESP_OK) {
        ESP_LOGW(AKA_PLAYER_TAG, "event %d not posted rc=%s", (int)id, esp_err_to_name(err));
    }
}

esp_err_t aka_player_port_call(const aka_player_cmd_t *command)
{
    if (task == NULL || xTaskGetCurrentTaskHandle() == task) {
        if (command->src != NULL) {
            command->src->close(command->src);
        }
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(callers, portMAX_DELAY);
    request = command;
    xSemaphoreGive(wake);
    xSemaphoreTake(done, portMAX_DELAY);
    const esp_err_t result = request_result;
    xSemaphoreGive(callers);
    return result;
}

static void player_task(void *arg)
{
    (void)arg;
    for (;;) {
        const uint32_t sleep_ms = aka_player_engine_step(aka_player_port_now_ms());
        const TickType_t ticks = sleep_ms == AKA_PLAYER_IDLE ? portMAX_DELAY
                                                             : pdMS_TO_TICKS(sleep_ms);
        if (xSemaphoreTake(wake, ticks) == pdTRUE) {
            request_result = aka_player_engine_handle(request);
            xSemaphoreGive(done);
        }
    }
}

static esp_err_t player_init(void)
{
    esp_err_t err = aka_player_engine_init();
    if (err != ESP_OK) {
        return err;
    }
    callers = xSemaphoreCreateMutex();
    wake = xSemaphoreCreateBinary();
    done = xSemaphoreCreateBinary();
    if (callers == NULL || wake == NULL || done == NULL) {
        return ESP_ERR_NO_MEM;
    }
    // The stack is in PSRAM: internal RAM is scarce. So this task must not call
    // esp_light_sleep_start(), which refuses such a caller.
    return xTaskCreatePinnedToCoreWithCaps(player_task, "player", TASK_STACK_BYTES, NULL,
                                           TASK_PRIORITY, &task, TASK_CORE,
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
                   == pdPASS
               ? ESP_OK
               : ESP_ERR_NO_MEM;
}

static esp_err_t player_shutdown(void)
{
    if (task == NULL) {
        return ESP_OK;
    }
    const aka_player_cmd_t command = {.op = AKA_PLAYER_OP_SHUTDOWN};
    return aka_player_port_call(&command);
}

AKA_MODULE(aka_player, player_init, MODULE_PRIORITY);
AKA_SHUTDOWN(aka_player, player_shutdown, SHUTDOWN_PRIORITY);
