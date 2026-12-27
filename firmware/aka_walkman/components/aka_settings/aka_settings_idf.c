// aka_settings on the board: locks, events, the silent output, the task that
// saves, and the modules.
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "aka_module.h"
#include "aka_sd.h"
#include "aka_settings_port.h"
#include "aka_settings_priv.h"
#include "aka_shutdown.h"
#include "aka_str.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TAG AKA_SETTINGS_TAG
// Before the console and after every driver and service: the volume is in
// place before anything can ask for sound.
#define APPLY_PRIORITY 225 // after aka_dsp (220)
#define RESUME_PRIORITY 850 // after the card, the library and the screens
#define SHUTDOWN_PRIORITY 0 // save before the player stops

#define TASK_CORE 0
#define TASK_PRIORITY 2
#define TASK_STACK_BYTES 6144
#define REBOOT_STACK_BYTES 4096
#define TICK_MS 500
#define RESUME_WAIT_MS 8000
#define SAVE_WAIT_MS 2000
#define REBOOT_DELAY_MS 200 // the console's "OK" gets out first
#define SHUTDOWN_BUDGET_MS 3000
#define POST_TIMEOUT_MS 20
#define SINK_DELAY_MS 10
#define US_PER_MS 1000
#define QUEUE_DIR AKA_SD_MOUNT_POINT "/.aka"
#define LANGUAGE_PATH "/assets/aka_settings/lang_%s.txt"

static SemaphoreHandle_t locks[AKA_SETTINGS_LOCK_COUNT];
static StaticSemaphore_t lock_memory[AKA_SETTINGS_LOCK_COUNT];
static TaskHandle_t task;
static SemaphoreHandle_t resumed;
static SemaphoreHandle_t saved;
static atomic_bool save_wanted;

// Before any module runs: another component may read a setting early.
__attribute__((constructor)) static void create_locks(void)
{
    for (int i = 0; i < AKA_SETTINGS_LOCK_COUNT; i++) {
        locks[i] = xSemaphoreCreateMutexStatic(&lock_memory[i]);
    }
}

void aka_settings_port_lock(aka_settings_lock_t lock)
{
    xSemaphoreTake(locks[lock], portMAX_DELAY);
}

void aka_settings_port_unlock(aka_settings_lock_t lock)
{
    xSemaphoreGive(locks[lock]);
}

void aka_settings_port_changed(const char *key)
{
    aka_event_setting_t payload = {0};
    snprintf(payload.key, sizeof(payload.key), "%s", key);
    const esp_err_t err = esp_event_post(AKA_EVENT, AKA_EVENT_SETTING_CHANGED, &payload,
                                         sizeof(payload), pdMS_TO_TICKS(POST_TIMEOUT_MS));
    // ESP_ERR_INVALID_STATE: a setting read before the event loop is there.
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "change not posted key=%s rc=%s", key, esp_err_to_name(err));
    }
}

uint32_t aka_settings_port_random(void)
{
    return esp_random();
}

const char *aka_settings_port_queue_dir(void)
{
    return QUEUE_DIR;
}

bool aka_settings_port_card_ready(void)
{
    return aka_sd_is_mounted();
}

// ---------------- the output that drops everything ----------------

static esp_err_t silent_open(void *ctx, int rate, int bits)
{
    (void)ctx;
    (void)rate;
    (void)bits;
    return ESP_OK;
}

// Slower than real playback, so that no track runs out before it is paused.
static esp_err_t silent_write(void *ctx, const int32_t *frames, size_t n, size_t *written,
                              uint32_t timeout_ms)
{
    (void)ctx;
    (void)frames;
    (void)timeout_ms;
    vTaskDelay(pdMS_TO_TICKS(SINK_DELAY_MS));
    *written = n;
    return ESP_OK;
}

static void silent_close(void *ctx)
{
    (void)ctx;
}

const aka_audio_sink_t *aka_settings_port_silent_sink(void)
{
    static const aka_audio_sink_t sink = {
        .open = silent_open, .write = silent_write, .close = silent_close};
    return &sink;
}

// ---------------- restart ----------------

// What the one restart that is under way was asked for.
static struct {
    bool reset_first;
    void (*failed)(void);
} reboot;
static atomic_bool rebooting;

static void reboot_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(REBOOT_DELAY_MS));
    const esp_err_t err = reboot.reset_first ? aka_settings_reset() : ESP_OK;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "reset failed rc=%s", esp_err_to_name(err));
        if (reboot.failed != NULL) {
            reboot.failed();
        }
        atomic_store(&rebooting, false);
        vTaskDelete(NULL);
    }
    aka_shutdown_run(SHUTDOWN_BUDGET_MS);
    esp_restart();
}

esp_err_t aka_settings_port_reboot(bool reset_first, void (*failed)(void))
{
    if (atomic_exchange(&rebooting, true)) {
        return ESP_OK; // already on the way
    }
    reboot.reset_first = reset_first;
    reboot.failed = failed;
    if (xTaskCreatePinnedToCore(reboot_task, "settings_boot", REBOOT_STACK_BYTES, NULL,
                                TASK_PRIORITY, NULL, TASK_CORE) == pdPASS) {
        return ESP_OK;
    }
    atomic_store(&rebooting, false);
    return ESP_ERR_NO_MEM;
}

// ---------------- the task and the modules ----------------

static void settings_task(void *arg)
{
    (void)arg;
    aka_settings_resume();
    ESP_LOGI(TAG, "task stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    xSemaphoreGive(resumed);
    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(TICK_MS));
        aka_settings_builtin_observe();
        if (atomic_exchange(&save_wanted, false)) {
            aka_settings_state_save();
            xSemaphoreGive(saved);
        } else {
            aka_settings_state_tick((uint32_t)(esp_timer_get_time() / US_PER_MS));
        }
    }
}

// The task has the stack for the card; a handler's is small.
static esp_err_t settings_shutdown(void)
{
    if (task == NULL) {
        return ESP_OK;
    }
    (void)xSemaphoreTake(saved, 0); // left over from a wait that timed out
    atomic_store(&save_wanted, true);
    xTaskNotifyGive(task);
    return xSemaphoreTake(saved, pdMS_TO_TICKS(SAVE_WAIT_MS)) == pdTRUE ? ESP_OK
                                                                       : ESP_ERR_TIMEOUT;
}

static void load_language(void)
{
    char code[8];
    char path[48];
    if (aka_settings_get_str("language", code, sizeof(code)) != ESP_OK
        || strcmp(code, "en") == 0 || strchr(code, '/') != NULL) {
        return;
    }
    snprintf(path, sizeof(path), LANGUAGE_PATH, code);
    if (aka_str_load(path) < 0) {
        ESP_LOGW(TAG, "no strings for language=%s", code);
    }
}

// Every setting is read now, so that no screen reads storage while it draws.
static void load_all(void)
{
    char value[8];
    for (const char *key = aka_settings_next_key(NULL); key != NULL;
         key = aka_settings_next_key(key)) {
        (void)aka_settings_show(key, value, sizeof(value)); // only to load it
    }
}

static esp_err_t apply_init(void)
{
    load_all();
    load_language();
    aka_settings_builtin_apply(); // a part that fails is logged and tried again
    return ESP_OK;
}

static esp_err_t resume_init(void)
{
    resumed = xSemaphoreCreateBinary();
    saved = xSemaphoreCreateBinary();
    // Stack in PSRAM. The task saves to NVS, which is safe on such a stack only
    // with CONFIG_SPIRAM_XIP_FROM_PSRAM (sdkconfig.defaults).
    if (resumed == NULL || saved == NULL
        || xTaskCreatePinnedToCoreWithCaps(settings_task, "settings", TASK_STACK_BYTES, NULL,
                                           TASK_PRIORITY, &task, TASK_CORE,
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    // Boot goes on when the track is back: no command meets half a queue.
    if (xSemaphoreTake(resumed, pdMS_TO_TICKS(RESUME_WAIT_MS)) != pdTRUE) {
        ESP_LOGW(TAG, "resume slow");
    }
    return ESP_OK;
}

AKA_MODULE(aka_settings, apply_init, APPLY_PRIORITY);
AKA_MODULE(aka_settings_resume, resume_init, RESUME_PRIORITY);
AKA_SHUTDOWN(aka_settings, settings_shutdown, SHUTDOWN_PRIORITY);
