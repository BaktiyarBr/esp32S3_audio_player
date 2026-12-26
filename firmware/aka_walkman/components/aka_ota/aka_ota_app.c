// The player's update task: the check at boot, installs asked for from the menu
// or the console, the restart afterwards and the confirmation of a new image.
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
#define QUEUE_LENGTH 4
#define CRASH_PRIORITY 1
// A feature: after the card, the UI and the player.
#define APP_PRIORITY 800
// After every other module, so that "boot ok" follows at once.
#define TRIAL_PRIORITY 100000
#define BOOT_CHECK_DELAY_MS 1500
#define CONFIRM_AFTER_US (30 * 1000 * 1000)
#define RESTART_DELAY_MS 1000
#define RESTART_SHUTDOWN_MS 3000
#define UI_ERROR_CODE "E03"

static const char *TAG = "ota";

typedef enum {
    REQUEST_BOOT,
    REQUEST_CONSOLE,
    REQUEST_MENU,
    REQUEST_CONFIRM,
    REQUEST_RESTART,
} request_t;

static QueueHandle_t queue;
static SemaphoreHandle_t console_done;
static atomic_int last_result = AKA_OTA_NO_FILE;
static atomic_bool installing;

static esp_err_t post(request_t request)
{
    if (queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return xQueueSend(queue, &request, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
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

static aka_ota_result_t update(aka_ota_from_t from)
{
    if (aka_ota_files_present(AKA_OTA_UPDATE_DIR) && !aka_ota_flash_on_trial()) {
        // Fades out. An error only says that nothing was playing.
        (void)aka_player_stop();
    }
    int shown = -1;
    atomic_store(&installing, true);
    const aka_ota_result_t result = aka_ota_run(true, show_progress, &shown);
    atomic_store(&installing, false);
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

static void handle(request_t request)
{
    aka_ota_result_t result = AKA_OTA_NO_FILE;
    switch (request) {
    case REQUEST_BOOT:
        vTaskDelay(pdMS_TO_TICKS(BOOT_CHECK_DELAY_MS)); // behind the splash
        result = aka_ota_files_present(AKA_OTA_UPDATE_DIR) ? update(AKA_OTA_FROM_BOOT)
                                                            : AKA_OTA_NO_FILE;
        break;
    case REQUEST_CONSOLE:
        result = update(AKA_OTA_FROM_CONSOLE);
        xSemaphoreGive(console_done);
        break;
    case REQUEST_MENU:
        result = update(AKA_OTA_FROM_MENU);
        break;
    case REQUEST_CONFIRM:
        confirm();
        return;
    case REQUEST_RESTART:
        restart();
        return;
    }
    if (result == AKA_OTA_OK) {
        restart();
    }
}

static void update_task(void *arg)
{
    (void)arg;
    for (;;) {
        request_t request;
        if (xQueueReceive(queue, &request, portMAX_DELAY) == pdTRUE) {
            handle(request);
        }
    }
}

aka_ota_result_t aka_ota_app_install(void)
{
    if (console_done == NULL) {
        return AKA_OTA_FLASH_ERROR;
    }
    (void)xSemaphoreTake(console_done, 0);
    if (post(REQUEST_CONSOLE) != ESP_OK) {
        return AKA_OTA_BUSY;
    }
    (void)xSemaphoreTake(console_done, portMAX_DELAY);
    return (aka_ota_result_t)atomic_load(&last_result);
}

void aka_ota_app_start_from_menu(void)
{
    if (post(REQUEST_MENU) != ESP_OK) {
        ESP_LOGE(TAG, "update task busy");
    }
}

aka_ota_result_t aka_ota_app_last_result(void)
{
    return (aka_ota_result_t)atomic_load(&last_result);
}

esp_err_t aka_ota_app_recovery(void)
{
    // Both write otadata.
    if (atomic_load(&installing)) {
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t err = aka_ota_flash_select_recovery();
    return err != ESP_OK ? err : post(REQUEST_RESTART);
}

static esp_err_t app_init(void)
{
    queue = xQueueCreate(QUEUE_LENGTH, sizeof(request_t));
    console_done = xSemaphoreCreateBinary();
    if (queue == NULL || console_done == NULL ||
        xTaskCreatePinnedToCore(update_task, "ota", TASK_STACK_BYTES, NULL, TASK_PRIORITY, NULL,
                                TASK_CORE) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return post(REQUEST_BOOT);
}

static void confirm_due(void *arg)
{
    (void)arg;
    (void)post(REQUEST_CONFIRM);
}

// A new image is confirmed 30 s after it got through every module.
static esp_err_t trial_init(void)
{
    if (!aka_ota_flash_on_trial()) {
        return ESP_OK;
    }
    ESP_LOGI(TAG, "new image on trial for %d s", CONFIRM_AFTER_US / 1000000);
    const esp_timer_create_args_t args = {.callback = confirm_due, .name = "ota_confirm"};
    esp_timer_handle_t timer = NULL;
    const esp_err_t err = esp_timer_create(&args, &timer);
    return err != ESP_OK ? err : esp_timer_start_once(timer, CONFIRM_AFTER_US);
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
AKA_MODULE(aka_ota_trial, trial_init, TRIAL_PRIORITY);
