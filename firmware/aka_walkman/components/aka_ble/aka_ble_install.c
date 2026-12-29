// Installs an image that came over Bluetooth with ticket 029's verification and
// install: aka_ota_install() checks the signature over the whole image before
// anything is erased, writes the other slot, reads it back and only then
// switches. The same as an update from the card, but the source is memory.
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "aka_ble_priv.h"
#include "esp_log.h"
#include "sdkconfig.h"

#if CONFIG_AKA_OTA

#include "aka_ota.h"
#include "aka_ota_flash.h"
#include "aka_player.h"
#include "aka_shutdown.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// As the update from the card (aka_ota_app.c): an internal stack for the
// signature check and the flash writes, only while installing.
#define TASK_STACK_BYTES 8192
#define TASK_PRIORITY 2
#define TASK_CORE 0
#define BUFFER_BYTES (16 * 1024)
#define BUFFER_MIN_BYTES (4 * 1024)
#define BUFFER_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)
#define RESTART_DELAY_MS 1000 // the device hears the result
#define RESTART_SHUTDOWN_MS 3000

static const char *TAG = AKA_BLE_TAG;
static const char *OTA_TAG = "ota"; // the same result lines as from the card

static atomic_flag flash_in_use = ATOMIC_FLAG_INIT; // the slot that is written

// An install and a stack that goes down exclude each other.
enum { GATE_OPEN, GATE_INSTALLING, GATE_BLOCKED };
static atomic_int gate = GATE_OPEN;

static bool gate_take(int to)
{
    int expected = GATE_OPEN;
    return atomic_compare_exchange_strong(&gate, &expected, to);
}

bool aka_ble_install_block(void)
{
    return gate_take(GATE_BLOCKED);
}

void aka_ble_install_allow(void)
{
    atomic_store(&gate, GATE_OPEN);
}

typedef struct {
    const uint8_t *image;
    aka_ble_dfu_start_t start;
    int shown;
} job_t;

// ---------------- one install at a time, from the card or from here --------

aka_ota_result_t __real_aka_ota_run(bool check_version, void (*progress)(void *ctx, int percent),
                                    void *ctx);
aka_ota_result_t __wrap_aka_ota_run(bool check_version, void (*progress)(void *ctx, int percent),
                                    void *ctx);

// CMakeLists.txt sends aka_ota_run() through here: it has a lock of its own,
// which the install below cannot take.
aka_ota_result_t __wrap_aka_ota_run(bool check_version, void (*progress)(void *ctx, int percent),
                                    void *ctx)
{
    if (atomic_flag_test_and_set(&flash_in_use)) {
        ESP_LOGE(OTA_TAG, "%s", aka_ota_result_text(AKA_OTA_BUSY));
        return AKA_OTA_BUSY;
    }
    const aka_ota_result_t result = __real_aka_ota_run(check_version, progress, ctx);
    atomic_flag_clear(&flash_in_use);
    return result;
}

static aka_ble_dfu_code_t code_of(aka_ota_result_t result)
{
    switch (result) {
    case AKA_OTA_OK: return AKA_BLE_DFU_OK;
    case AKA_OTA_SIG_MISSING: return AKA_BLE_DFU_SIG_MISSING;
    case AKA_OTA_SIG_INVALID: return AKA_BLE_DFU_SIG_INVALID;
    case AKA_OTA_BOARD_MISMATCH: return AKA_BLE_DFU_BOARD_MISMATCH;
    case AKA_OTA_NOT_NEWER: return AKA_BLE_DFU_NOT_NEWER;
    case AKA_OTA_SIZE_MISMATCH: return AKA_BLE_DFU_SIZE_MISMATCH;
    case AKA_OTA_TOO_LARGE: return AKA_BLE_DFU_TOO_LARGE;
    case AKA_OTA_FLASH_ERROR: return AKA_BLE_DFU_FLASH_ERROR;
    case AKA_OTA_UNCONFIRMED: return AKA_BLE_DFU_UNCONFIRMED;
    case AKA_OTA_BUSY: return AKA_BLE_DFU_BUSY;
    case AKA_OTA_NO_MEMORY: return AKA_BLE_DFU_NO_MEMORY;
    default: return AKA_BLE_DFU_FAILED;
    }
}

// What can be refused before the image is sent. The signature itself needs the
// whole image and is checked by the install.
static aka_ota_result_t check(const aka_ble_dfu_start_t *start)
{
    aka_ota_sig_t sig;
    const aka_ota_result_t parsed = aka_ota_sig_parse(start->sig, sizeof(start->sig), &sig);
    if (parsed != AKA_OTA_OK) {
        return parsed;
    }
    if (strcmp(sig.board, AKA_OTA_BOARD_ID) != 0) {
        return AKA_OTA_BOARD_MISMATCH;
    }
    if (sig.image_bytes != start->size || strcmp(sig.version, start->version) != 0) {
        return AKA_OTA_SIZE_MISMATCH;
    }
    if (!aka_ota_version_newer(sig.version, esp_app_get_description()->version)) {
        return AKA_OTA_NOT_NEWER;
    }
    if (aka_ota_flash_on_trial()) {
        return AKA_OTA_UNCONFIRMED;
    }
    const esp_partition_t *slot = aka_ota_flash_slot(0); // both are of one size
    if (slot == NULL) {
        return AKA_OTA_FLASH_ERROR;
    }
    return start->size > slot->size ? AKA_OTA_TOO_LARGE : AKA_OTA_OK;
}

aka_ble_dfu_code_t aka_ble_install_check(const aka_ble_dfu_start_t *start)
{
    const aka_ota_result_t result = check(start);
    if (result != AKA_OTA_OK) {
        ESP_LOGE(OTA_TAG, "%s", aka_ota_result_text(result));
    }
    return code_of(result);
}

static void report(aka_ble_dfu_type_t type, uint8_t code)
{
    const aka_ble_dfu_status_t status = {.type = (uint8_t)type, .code = code};
    aka_ble_gatt_notify(&status);
}

static esp_err_t read_image(void *ctx, uint32_t offset, void *data, size_t len)
{
    const job_t *job = ctx;
    if (offset > job->start.size || len > job->start.size - offset) {
        return ESP_ERR_INVALID_SIZE;
    }
    memcpy(data, job->image + offset, len);
    return ESP_OK;
}

static void progress(void *ctx, int percent)
{
    job_t *job = ctx;
    if (percent != job->shown) {
        job->shown = percent;
        report(AKA_BLE_DFU_INSTALLING, (uint8_t)percent);
        // As from the card: a refused image leaves no screen behind.
        if (percent > AKA_OTA_PERCENT_CHECKED) {
            aka_ble_post_update(AKA_BLE_UPDATE_INSTALLING, percent);
        }
    }
}

// Whether what arrived is what START announced, before the flash is touched.
static bool sha_matches(const job_t *job, const aka_ota_target_t *target, uint8_t *buffer,
                        size_t buffer_bytes)
{
    uint8_t digest[AKA_OTA_DIGEST_BYTES];
    esp_err_t err = target->hash_start(target->ctx);
    for (uint32_t at = 0; err == ESP_OK && at < job->start.size;) {
        const uint32_t left = job->start.size - at;
        const size_t piece = left < buffer_bytes ? left : buffer_bytes;
        memcpy(buffer, job->image + at, piece);
        err = target->hash_update(target->ctx, buffer, piece);
        at += piece;
    }
    // Always, so that the hash is given back.
    const esp_err_t finished = target->hash_finish(target->ctx, digest);
    return err == ESP_OK && finished == ESP_OK
           && memcmp(digest, job->start.sha256, sizeof(digest)) == 0;
}

// Installs into the slot that is not running (aka_ota_run.c does the same).
static aka_ble_dfu_code_t install_into_free_slot(job_t *job, uint8_t *buffer, size_t buffer_bytes,
                                                 int *slot)
{
    aka_otadata_t data;
    const esp_err_t err = aka_ota_flash_read_otadata(&data);
    const int running = aka_ota_flash_running_slot();
    if (err != ESP_OK || running == AKA_OTA_SLOT_NONE || aka_ota_flash_on_trial()) {
        ESP_LOGE(OTA_TAG, "%s", aka_ota_result_text(AKA_OTA_FLASH_ERROR));
        return err == ESP_OK && aka_ota_flash_on_trial() ? AKA_BLE_DFU_UNCONFIRMED
                                                         : AKA_BLE_DFU_FLASH_ERROR;
    }
    const bool none[AKA_OTA_SLOTS] = {false}; // asked in the recovery app only
    const int keep = aka_otadata_keep_slot(&data, running, none);
    *slot = 1 - keep;
    const aka_ota_target_t target = aka_ota_flash_target(*slot, keep);
    if (keep == AKA_OTA_SLOT_NONE || target.slot_bytes == 0) {
        return AKA_BLE_DFU_FLASH_ERROR;
    }
    if (!sha_matches(job, &target, buffer, buffer_bytes)) {
        ESP_LOGE(TAG, "update sha256 mismatch");
        return AKA_BLE_DFU_SHA_MISMATCH;
    }
    const aka_ota_source_t source = {.ctx = job, .bytes = job->start.size, .read = read_image};
    const aka_ota_install_t install = {
        .source = &source,
        .target = &target,
        .running_version = esp_app_get_description()->version,
        .buffer = buffer,
        .buffer_bytes = buffer_bytes,
        .progress = progress,
        .progress_ctx = job,
    };
    ESP_LOGI(OTA_TAG, "update start slot=ota_%d buffer=%u heap_int=%u", *slot,
             (unsigned)buffer_bytes, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    const aka_ota_result_t result = aka_ota_install(&install, job->start.sig,
                                                    sizeof(job->start.sig), NULL);
    if (result != AKA_OTA_OK) {
        ESP_LOGE(OTA_TAG, "%s", aka_ota_result_text(result));
    }
    return code_of(result);
}

static aka_ble_dfu_code_t run(job_t *job, int *slot)
{
    if (atomic_flag_test_and_set(&flash_in_use)) {
        ESP_LOGE(OTA_TAG, "%s", aka_ota_result_text(AKA_OTA_BUSY));
        return AKA_BLE_DFU_BUSY;
    }
    // Fades out. An error only says that nothing was playing.
    (void)aka_player_stop();
    size_t bytes = BUFFER_BYTES;
    uint8_t *buffer = heap_caps_malloc(bytes, BUFFER_CAPS);
    if (buffer == NULL) {
        bytes = BUFFER_MIN_BYTES;
        buffer = heap_caps_malloc(bytes, BUFFER_CAPS);
    }
    const aka_ble_dfu_code_t code = buffer == NULL
                                        ? AKA_BLE_DFU_NO_MEMORY
                                        : install_into_free_slot(job, buffer, bytes, slot);
    heap_caps_free(buffer);
    atomic_flag_clear(&flash_in_use);
    return code;
}

static void install_task(void *arg)
{
    job_t *job = arg;
    int slot = 0;
    const aka_ble_dfu_code_t code = run(job, &slot);
    if (code != AKA_BLE_DFU_OK) {
        report(AKA_BLE_DFU_ERROR, (uint8_t)code);
        aka_ble_post_update(AKA_BLE_UPDATE_FAILED, 0);
        aka_ble_gatt_install_finished();
        free(job);
        aka_ble_install_allow();
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(OTA_TAG, "update ok version=%s slot=ota_%d", job->start.version, slot);
    report(AKA_BLE_DFU_DONE, 0);
    aka_ble_post_update(AKA_BLE_UPDATE_RESTARTING, 100);
    ESP_LOGI(OTA_TAG, "restarting");
    vTaskDelay(pdMS_TO_TICKS(RESTART_DELAY_MS));
    aka_shutdown_run(RESTART_SHUTDOWN_MS);
    esp_restart();
}

esp_err_t aka_ble_install_start(const uint8_t *image, const aka_ble_dfu_start_t *start)
{
    job_t *job = heap_caps_malloc(sizeof(*job), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (job == NULL) {
        return ESP_ERR_NO_MEM;
    }
    *job = (job_t){.image = image, .start = *start, .shown = -1};
    if (!gate_take(GATE_INSTALLING)) {
        free(job);
        return ESP_ERR_INVALID_STATE; // the stack is going down
    }
    if (xTaskCreatePinnedToCore(install_task, "ble_ota", TASK_STACK_BYTES, job, TASK_PRIORITY, NULL,
                                TASK_CORE)
        != pdPASS) {
        ESP_LOGE(TAG, "no memory for the update task");
        aka_ble_install_allow();
        free(job);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

#else // a build without updates: the service refuses every image

bool aka_ble_install_block(void)
{
    return true;
}

void aka_ble_install_allow(void) {}

aka_ble_dfu_code_t aka_ble_install_check(const aka_ble_dfu_start_t *start)
{
    (void)start;
    return AKA_BLE_DFU_FAILED;
}

esp_err_t aka_ble_install_start(const uint8_t *image, const aka_ble_dfu_start_t *start)
{
    (void)image;
    (void)start;
    return ESP_ERR_NOT_SUPPORTED;
}

#endif
