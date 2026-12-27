// The player's update task: the check at boot, installs asked for from the menu
// or the console, the restart afterwards and the confirmation of a new image.
// Internal memory is scarce, so the task and its stack exist only while there
// is a request to serve.
#include <stdatomic.h>
#include <stdlib.h>

#include "aka_module.h"
#include "aka_ota.h"
#include "aka_ota_app.h"
#include "aka_ota_files.h"
#include "aka_ota_flash.h"
#include "aka_ota_slots.h"
#include "aka_player.h"
#include "aka_screen_extra.h"
#include "aka_shutdown.h"
#include "aka_ui.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

// Its stack holds the signature check; flash writes need it internal.
#define TASK_STACK_BYTES 8192
#define TASK_PRIORITY 2
#define TASK_CORE 0
#define HEAP_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#define QUEUE_LENGTH 4
#define CRASH_PRIORITY 1
// A feature: after the card, the UI and the player.
#define APP_PRIORITY 800
// After every other module, so that "boot ok" follows at once.
#define TRIAL_PRIORITY 100000
#define BOOT_CHECK_DELAY_MS 1500
#define CONFIRM_AFTER_US (30 * 1000 * 1000)
#define CONFIRM_RETRY_US (5 * 1000 * 1000)
#define RESTART_DELAY_MS 1000
#define RESTART_SHUTDOWN_MS 3000
#define UI_ERROR_CODE "E03"

static const char *TAG = "ota";

typedef enum {
    REQUEST_BOOT,
    REQUEST_CONSOLE,
    REQUEST_CONSOLE_FORCE, // any version
    REQUEST_MENU,
    REQUEST_CONFIRM,
    REQUEST_RECOVERY,
} request_t;

static QueueHandle_t queue;
static SemaphoreHandle_t task_lock; // guards `task_running` and the last look
static bool task_running;           // at the queue before the task ends
static esp_timer_handle_t confirm_timer;
static SemaphoreHandle_t console_done;
static atomic_int last_result = AKA_OTA_NO_FILE;
static atomic_int recovery_result = ESP_FAIL;

static void update_task(void *arg);

// Queues a request and starts the task if there is none.
static esp_err_t post(request_t request)
{
    if (queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    (void)xSemaphoreTake(task_lock, portMAX_DELAY);
    if (!task_running) {
        // Internal memory is scarce: say what there was.
        ESP_LOGI(TAG, "update task start heap_int=%u largest=%u",
                 (unsigned)heap_caps_get_free_size(HEAP_CAPS),
                 (unsigned)heap_caps_get_largest_free_block(HEAP_CAPS));
        task_running = xTaskCreatePinnedToCore(update_task, "ota", TASK_STACK_BYTES, NULL,
                                               TASK_PRIORITY, NULL, TASK_CORE) == pdPASS;
    }
    esp_err_t err = task_running ? ESP_OK : ESP_ERR_NO_MEM;
    if (err == ESP_OK && xQueueSend(queue, &request, 0) != pdTRUE) {
        err = ESP_ERR_TIMEOUT;
    }
    (void)xSemaphoreGive(task_lock);
    if (err == ESP_ERR_NO_MEM) {
        ESP_LOGE(TAG, "no memory for the update task");
    }
    return err;
}

static void restart(void)
{
    ESP_LOGI(TAG, "restarting");
    vTaskDelay(pdMS_TO_TICKS(RESTART_DELAY_MS)); // lets the screen and the console show it
    aka_shutdown_run(RESTART_SHUTDOWN_MS);
    esp_restart();
}

// The progress screen is only told about a new percentage, and only once the
// image has passed every check: a refused file leaves no screen behind.
static void show_progress(void *ctx, int percent)
{
    int *shown = ctx;
    if (percent != *shown && percent > AKA_OTA_PERCENT_CHECKED) {
        *shown = percent;
        (void)aka_ui_progress(percent, percent < 100 ? "Installing" : "Restarting");
    }
}

static void show_failure(aka_ota_from_t from, aka_ota_result_t result)
{
    // A file that is still on the card from before is not worth a screen at
    // every start.
    const bool quiet = from == AKA_OTA_FROM_BOOT &&
                       (result == AKA_OTA_NOT_NEWER || result == AKA_OTA_UNCONFIRMED);
    if (result != AKA_OTA_NO_FILE && result != AKA_OTA_BUSY && !quiet) {
        (void)aka_ui_error(UI_ERROR_CODE);
    }
}

static aka_ota_result_t update(aka_ota_from_t from, bool check_version)
{
    if (aka_ota_files_present(AKA_OTA_UPDATE_DIR) && !aka_ota_flash_on_trial()) {
        // Fades out. An error only says that nothing was playing.
        (void)aka_player_stop();
    }
    int shown = -1;
    const aka_ota_result_t result = aka_ota_run(check_version, show_progress, &shown);
    atomic_store(&last_result, result);
    if (result != AKA_OTA_OK) {
        show_failure(from, result);
        aka_ui_redraw();
    }
    return result;
}

static void confirm(void)
{
    if (!aka_ota_flash_on_trial()) {
        return;
    }
    const esp_err_t err = aka_ota_flash_confirm();
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "image confirmed");
    } else {
        ESP_LOGE(TAG, "confirm rc=%s", esp_err_to_name(err));
    }
}

// Looks for an update at start. Not right after a rollback: if the files of
// the image that failed could not be renamed, it would be installed again. Not
// over a development build either: its version cannot be compared, so a file
// left on the card would replace what was just flashed.
static aka_ota_result_t boot_check(void)
{
    vTaskDelay(pdMS_TO_TICKS(BOOT_CHECK_DELAY_MS)); // behind the splash
    if (aka_ota_app_rolled_back() || !aka_ota_files_present(AKA_OTA_UPDATE_DIR)) {
        return AKA_OTA_NO_FILE;
    }
    const char *version = esp_app_get_description()->version;
    if (!aka_ota_version_is_release(version)) {
        ESP_LOGW(TAG, "development build %s: not installing at start, use `ota sd`", version);
        return AKA_OTA_NO_FILE;
    }
    return update(AKA_OTA_FROM_BOOT, true);
}

// Here, so that otadata is never changed by two requests at once, and no
// switch happens between a finished install and its restart.
static esp_err_t select_recovery(void)
{
    // On trial the running image has no entry to come back to.
    return aka_ota_flash_on_trial() ? ESP_ERR_INVALID_STATE : aka_ota_flash_select_recovery();
}

static void handle(request_t request)
{
    aka_ota_result_t result = AKA_OTA_NO_FILE;
    switch (request) {
    case REQUEST_BOOT:
        result = boot_check();
        break;
    case REQUEST_CONSOLE:
    case REQUEST_CONSOLE_FORCE:
        result = update(AKA_OTA_FROM_CONSOLE, request == REQUEST_CONSOLE);
        xSemaphoreGive(console_done);
        break;
    case REQUEST_MENU:
        result = update(AKA_OTA_FROM_MENU, true);
        break;
    case REQUEST_CONFIRM:
        confirm();
        return;
    case REQUEST_RECOVERY: {
        const esp_err_t err = select_recovery();
        atomic_store(&recovery_result, err);
        xSemaphoreGive(console_done);
        if (err == ESP_OK) {
            restart();
        }
        return;
    }
    }
    if (result == AKA_OTA_OK) {
        restart();
    }
}

// Ends the task if nothing is waiting. Does not return then.
static void end_if_idle(void)
{
    (void)xSemaphoreTake(task_lock, portMAX_DELAY);
    if (uxQueueMessagesWaiting(queue) == 0) {
        task_running = false;
        ESP_LOGI(TAG, "update task done stack_free=%u",
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));
        (void)xSemaphoreGive(task_lock);
        vTaskDelete(NULL);
    }
    (void)xSemaphoreGive(task_lock);
}

static void update_task(void *arg)
{
    (void)arg;
    for (;;) {
        request_t request;
        while (xQueueReceive(queue, &request, 0) == pdTRUE) {
            handle(request);
        }
        end_if_idle();
    }
}

// Hands a request to the update task and waits for it. For the console task
// only: there is one semaphore. An error means that the task cannot take it.
static esp_err_t run_for_console(request_t request)
{
    if (console_done == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    (void)xSemaphoreTake(console_done, 0);
    const esp_err_t err = post(request);
    if (err == ESP_OK) {
        (void)xSemaphoreTake(console_done, portMAX_DELAY);
    }
    return err;
}

aka_ota_result_t aka_ota_app_install(bool force)
{
    const esp_err_t err = run_for_console(force ? REQUEST_CONSOLE_FORCE : REQUEST_CONSOLE);
    if (err != ESP_OK) {
        return err == ESP_ERR_NO_MEM ? AKA_OTA_NO_MEMORY : AKA_OTA_BUSY;
    }
    return (aka_ota_result_t)atomic_load(&last_result);
}

bool aka_ota_app_busy(void)
{
    if (task_lock == NULL) {
        return false;
    }
    (void)xSemaphoreTake(task_lock, portMAX_DELAY);
    const bool busy = task_running;
    (void)xSemaphoreGive(task_lock);
    return busy;
}

void aka_ota_app_start_from_menu(void)
{
    const esp_err_t err = post(REQUEST_MENU);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "update not started rc=%s", esp_err_to_name(err));
        (void)aka_ui_error(UI_ERROR_CODE);
    }
}

aka_ota_result_t aka_ota_app_last_result(void)
{
    return (aka_ota_result_t)atomic_load(&last_result);
}

esp_err_t aka_ota_app_recovery(void)
{
    const esp_err_t err = run_for_console(REQUEST_RECOVERY);
    return err != ESP_OK ? err : (esp_err_t)atomic_load(&recovery_result);
}

static esp_err_t app_init(void)
{
    queue = xQueueCreate(QUEUE_LENGTH, sizeof(request_t));
    task_lock = xSemaphoreCreateMutex();
    console_done = xSemaphoreCreateBinary();
    if (queue == NULL || task_lock == NULL || console_done == NULL) {
        return ESP_ERR_NO_MEM;
    }
    return aka_ota_files_present(AKA_OTA_UPDATE_DIR) ? post(REQUEST_BOOT) : ESP_OK;
}

// A confirmation that gets lost would mean a rollback at the next reset.
static void confirm_due(void *arg)
{
    (void)arg;
    if (post(REQUEST_CONFIRM) != ESP_OK) {
        const esp_err_t err = esp_timer_start_once(confirm_timer, CONFIRM_RETRY_US);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "confirm timer rc=%s", esp_err_to_name(err));
        }
    }
}

// A new image is confirmed 30 s after it got through every module.
static esp_err_t trial_init(void)
{
    if (!aka_ota_flash_on_trial()) {
        return ESP_OK;
    }
    ESP_LOGI(TAG, "new image on trial for %d s", CONFIRM_AFTER_US / 1000000);
    const esp_timer_create_args_t args = {.callback = confirm_due, .name = "ota_confirm"};
    const esp_err_t err = esp_timer_create(&args, &confirm_timer);
    return err != ESP_OK ? err : esp_timer_start_once(confirm_timer, CONFIRM_AFTER_US);
}

#if CONFIG_AKA_OTA_TEST_CRASH
// To test the rollback: an image that dies right after it starts.
static esp_err_t test_crash(void)
{
    ESP_LOGE(TAG, "test build: crashing now");
    abort();
}

AKA_MODULE(aka_ota_test_crash, test_crash, CRASH_PRIORITY);
#endif

AKA_MODULE(aka_ota, app_init, APP_PRIORITY);
AKA_MODULE(aka_ota_confirm, trial_init, TRIAL_PRIORITY);
