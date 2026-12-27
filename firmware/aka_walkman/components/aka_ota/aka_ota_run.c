// One update run on the board, for the player and the recovery app.
#include <stdatomic.h>

#include "aka_ota.h"
#include "aka_ota_files.h"
#include "aka_ota_flash.h"
#include "aka_sd.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

// Internal memory, so that neither the card nor the flash driver has to copy.
// The smaller size is for a heap that has no larger block left.
#define BUFFER_BYTES (16 * 1024)
#define BUFFER_MIN_BYTES (4 * 1024)
#define BUFFER_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)

static const char *TAG = "ota";

static atomic_flag running = ATOMIC_FLAG_INIT;

bool aka_ota_report_rollback(void)
{
    const bool rolled_back = aka_ota_flash_take_rollback();
    if (rolled_back) {
        ESP_LOGW(TAG, "rollback");
    }
    return rolled_back;
}

// The slot that must survive the update: see aka_otadata_keep_slot().
static esp_err_t keep_slot(int *keep)
{
    aka_otadata_t data;
    const esp_err_t err = aka_ota_flash_read_otadata(&data);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "otadata rc=%s", esp_err_to_name(err));
        return err;
    }
    const int running_slot = aka_ota_flash_running_slot();
    bool loadable[AKA_OTA_SLOTS] = {false};
    // Only the recovery app has to ask: it takes a moment per slot.
    if (running_slot == AKA_OTA_SLOT_NONE) {
        for (int slot = 0; slot < AKA_OTA_SLOTS; slot++) {
            loadable[slot] = aka_ota_flash_slot_loadable(slot);
        }
    }
    *keep = aka_otadata_keep_slot(&data, running_slot, loadable);
    return ESP_OK;
}

static aka_ota_result_t install(bool check_version, void (*progress)(void *ctx, int percent),
                                void *ctx)
{
    if (aka_ota_flash_on_trial()) {
        return AKA_OTA_UNCONFIRMED;
    }
    if (!aka_sd_is_mounted() || !aka_ota_files_present(AKA_OTA_UPDATE_DIR)) {
        return AKA_OTA_NO_FILE;
    }
    int keep = AKA_OTA_SLOT_NONE;
    if (keep_slot(&keep) != ESP_OK) {
        return AKA_OTA_FLASH_ERROR;
    }
    const int slot = keep == AKA_OTA_SLOT_NONE ? 0 : 1 - keep;
    const aka_ota_target_t target = aka_ota_flash_target(slot, keep);
    if (target.slot_bytes == 0) {
        return AKA_OTA_FLASH_ERROR;
    }
    size_t bytes = BUFFER_BYTES;
    uint8_t *buffer = heap_caps_malloc(bytes, BUFFER_CAPS);
    if (buffer == NULL) {
        bytes = BUFFER_MIN_BYTES;
        buffer = heap_caps_malloc(bytes, BUFFER_CAPS);
    }
    if (buffer == NULL) {
        return AKA_OTA_NO_MEMORY;
    }
    const aka_ota_install_t job = {
        .target = &target,
        .running_version = check_version ? esp_app_get_description()->version : NULL,
        .buffer = buffer,
        .buffer_bytes = bytes,
        .progress = progress,
        .progress_ctx = ctx,
    };
    ESP_LOGI(TAG, "update start slot=ota_%d buffer=%u heap_int=%u largest=%u", slot,
             (unsigned)bytes, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    aka_ota_sig_t info = {0};
    const aka_ota_result_t result = aka_ota_files_install(AKA_OTA_UPDATE_DIR, &job, &info);
    heap_caps_free(buffer);
    ESP_LOGI(TAG, "heap_int_min=%u since start",
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    if (result == AKA_OTA_OK) {
        ESP_LOGI(TAG, "update ok version=%s slot=ota_%d", info.version, slot);
    }
    return result;
}

aka_ota_result_t aka_ota_run(bool check_version, void (*progress)(void *ctx, int percent),
                             void *ctx)
{
    aka_ota_result_t result = AKA_OTA_BUSY;
    if (!atomic_flag_test_and_set(&running)) {
        result = install(check_version, progress, ctx);
        atomic_flag_clear(&running);
    }
    if (result == AKA_OTA_NO_FILE) {
        ESP_LOGI(TAG, "%s", aka_ota_result_text(result));
    } else if (result != AKA_OTA_OK) {
        ESP_LOGE(TAG, "%s", aka_ota_result_text(result));
    }
    return result;
}
