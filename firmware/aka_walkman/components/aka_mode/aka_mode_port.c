// aka_mode on the board: the tasks, the player, the settings, the source
// picker's event and the module.
#include <stdio.h>
#include <string.h>

#include "aka_mode_priv.h"
#include "aka_module.h"
#include "aka_player.h"
#include "aka_settings.h"
#include "aka_settings_priv.h" // aka_settings_state_save(): the position, now
#include "aka_ui.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TAG AKA_MODE_TAG
// After the saved track is back (850), before the console takes commands (900).
#define MODULE_PRIORITY 860
#define TASK_PRIORITY 2
#define TASK_CORE 0
#define STOP_POLL_MS 10
// The idle task frees what a task that deleted itself had.
#define SETTLE_MS 50
#define POST_TIMEOUT_MS 20
#define US_PER_MS 1000
#define DUMMY_PSRAM_BYTES (64 * 1024)
#define DUMMY_INTERNAL_BYTES (8 * 1024)

AKA_SETTING(boot_mode, STRING, AKA_MODE_LOCAL, 1, AKA_EVENT_NAME_LEN - 1, 0);
AKA_SETTING(last_mode, STRING, AKA_MODE_LOCAL, 1, AKA_EVENT_NAME_LEN - 1, 0);

static StaticSemaphore_t lock_memory;
static SemaphoreHandle_t lock;
static aka_session_info_t session; // behind the lock: too big for a stack
static portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;

// Before any module runs: a stack's component may ask for a mode early.
__attribute__((constructor)) static void create_lock(void)
{
    lock = xSemaphoreCreateMutexStatic(&lock_memory);
}

void aka_mode_port_lock(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
}

void aka_mode_port_unlock(void)
{
    xSemaphoreGive(lock);
}

void aka_mode_port_enter(void)
{
    portENTER_CRITICAL(&guard);
}

void aka_mode_port_exit(void)
{
    portEXIT_CRITICAL(&guard);
}

uint32_t aka_mode_port_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

size_t aka_mode_port_free_psram(void)
{
    return heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
}

size_t aka_mode_port_free_internal(void)
{
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void aka_mode_port_pause_player(void)
{
    const bool playing = aka_session_info(&session) == ESP_OK
                         && session.state == AKA_SESSION_PLAYING;
    const esp_err_t err = aka_player_pause(); // fades out
    // ESP_ERR_INVALID_STATE: nothing is loaded.
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "pause rc=%s", esp_err_to_name(err));
    }
    if (playing) {
        aka_settings_state_save();
    }
}

// ---------------- stop_fn, on a task that can be left behind ----------------

static void run_stop(aka_mode_stack_t *stack)
{
    const uint32_t began = aka_mode_port_now_ms();
    const esp_err_t err = stack->stop();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "stop name=%s rc=%s", stack->name, esp_err_to_name(err));
    }
    const uint32_t took = aka_mode_port_now_ms() - began;
    if (took >= AKA_MODE_STOP_TIMEOUT_MS) {
        ESP_LOGW(TAG, "stop returned late name=%s ms=%u", stack->name, (unsigned)took);
    }
    __atomic_store_n(&stack->stop_pending, false, __ATOMIC_RELEASE);
}

// Waits to be told to: made when the stack starts.
static void stop_task(void *arg)
{
    (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    run_stop(arg);
    vTaskDelete(NULL);
}

bool aka_mode_port_prepare_stop(aka_mode_stack_t *stack)
{
    TaskHandle_t task = NULL;
    if (xTaskCreatePinnedToCore(stop_task, "mode_stop", AKA_MODE_STACK_BYTES, stack, TASK_PRIORITY,
                                &task, TASK_CORE)
        != pdPASS) {
        return false;
    }
    stack->stop_task = task;
    return true;
}

void aka_mode_port_discard_stop(aka_mode_stack_t *stack)
{
    vTaskDelete(stack->stop_task); // it has done nothing yet and holds nothing
    stack->stop_task = NULL;
}

bool aka_mode_port_stop(aka_mode_stack_t *stack, uint32_t timeout_ms)
{
    __atomic_store_n(&stack->stop_pending, true, __ATOMIC_RELEASE);
    xTaskNotifyGive(stack->stop_task);
    stack->stop_task = NULL; // it deletes itself
    const uint32_t began = aka_mode_port_now_ms();
    while (__atomic_load_n(&stack->stop_pending, __ATOMIC_ACQUIRE)) {
        if (aka_mode_port_now_ms() - began >= timeout_ms) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(STOP_POLL_MS));
    }
    return true;
}

void aka_mode_port_settle(void)
{
    vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
}

// ---------------- the dummy stack of `mode test-cycle` ----------------

static void *dummy_psram;
static void *dummy_internal;

static esp_err_t dummy_stop(void)
{
    heap_caps_free(dummy_psram);
    heap_caps_free(dummy_internal);
    dummy_psram = NULL;
    dummy_internal = NULL;
    return ESP_OK;
}

static esp_err_t dummy_start(void)
{
    dummy_psram = heap_caps_malloc(DUMMY_PSRAM_BYTES, MALLOC_CAP_SPIRAM);
    dummy_internal = heap_caps_malloc(DUMMY_INTERNAL_BYTES, MALLOC_CAP_INTERNAL);
    if (dummy_psram == NULL || dummy_internal == NULL) {
        (void)dummy_stop();
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

aka_mode_stack_t *aka_mode_port_dummy(void)
{
    static aka_mode_stack_t dummy = {.name = "test",
                                     .start = dummy_start,
                                     .stop = dummy_stop,
                                     .needs = {.psram_mb = 1, .internal_kb = 8}};
    return &dummy;
}

// ---------------- what a switch leaves behind ----------------

void aka_mode_port_store(const char *name)
{
    const esp_err_t err = aka_settings_set_str("last_mode", name);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "last mode not stored rc=%s", esp_err_to_name(err));
    }
}

void aka_mode_port_changed(const char *old_name, const char *new_name)
{
    aka_event_mode_t payload = {0};
    snprintf(payload.old_mode, sizeof(payload.old_mode), "%s", old_name);
    snprintf(payload.new_mode, sizeof(payload.new_mode), "%s", new_name);
    // Not for long: a stack's handler on the event loop may be asking for a mode.
    const esp_err_t err = esp_event_post(AKA_EVENT, AKA_EVENT_MODE_CHANGED, &payload,
                                         sizeof(payload), pdMS_TO_TICKS(POST_TIMEOUT_MS));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "change not posted rc=%s", esp_err_to_name(err));
    }
}

// ---------------- asking for a mode ----------------

static void show(aka_mode_result_t result)
{
    const esp_err_t err = aka_ui_toast(aka_mode_reason(result));
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "toast rc=%s", esp_err_to_name(err));
    }
}

static void request_task(void *arg)
{
    (void)arg;
    for (aka_mode_stack_t *next = aka_mode_take(); next != NULL; next = aka_mode_take()) {
        const aka_mode_result_t result = aka_mode_switch(next, true);
        if (result != AKA_MODE_OK) {
            show(result);
        }
    }
    ESP_LOGD(TAG, "task stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    vTaskDelete(NULL);
}

esp_err_t aka_mode_request(const char *name)
{
    aka_mode_stack_t *next = name != NULL ? aka_mode_find(name) : NULL;
    if (next == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    // One task for all of them: asking often must not cost a stack each time.
    if (!aka_mode_ask(next)
        || xTaskCreatePinnedToCore(request_task, "mode", AKA_MODE_STACK_BYTES, NULL, TASK_PRIORITY,
                                   NULL, TASK_CORE)
               == pdPASS) {
        return ESP_OK;
    }
    const aka_mode_stack_t *dropped = aka_mode_ask_failed();
    if (dropped != NULL && dropped != next) { // its caller was told ESP_OK
        ESP_LOGE(TAG, "%s dropped: %s", dropped->name, aka_mode_reason(AKA_MODE_NO_MEMORY));
    }
    return ESP_ERR_NO_MEM;
}

// Runs on the event loop task: only asks.
static void on_source_select(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const aka_event_source_select_t *payload = data;
    const esp_err_t err = aka_mode_request(payload->mode);
    if (err != ESP_OK) {
        const aka_mode_result_t why = err == ESP_ERR_NOT_FOUND ? AKA_MODE_UNKNOWN
                                                               : AKA_MODE_NO_MEMORY;
        ESP_LOGE(TAG, "source %s failed: %s", payload->mode, aka_mode_reason(why));
        show(why);
    }
}

// ---------------- boot ----------------

static void read_name(const char *key, char name[AKA_EVENT_NAME_LEN])
{
    const esp_err_t err = aka_settings_get_str(key, name, AKA_EVENT_NAME_LEN);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s rc=%s", key, esp_err_to_name(err));
        snprintf(name, AKA_EVENT_NAME_LEN, "%s", AKA_MODE_LOCAL);
    }
}

static esp_err_t mode_init(void)
{
    const esp_err_t err = esp_event_handler_register(AKA_EVENT, AKA_EVENT_SOURCE_SELECT,
                                                     on_source_select, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "event handler rc=%s", esp_err_to_name(err));
    }
    char boot[AKA_EVENT_NAME_LEN];
    char last[AKA_EVENT_NAME_LEN];
    read_name("boot_mode", boot);
    read_name("last_mode", last);
    const char *target = aka_mode_boot_target(boot, last);
    if (strcmp(target, AKA_MODE_LOCAL) == 0) {
        return err;
    }
    // Not waited for: what a stack starts may take long.
    const esp_err_t asked = aka_mode_request(target);
    return err != ESP_OK ? err : asked;
}

AKA_MODULE(aka_mode, mode_init, MODULE_PRIORITY);
