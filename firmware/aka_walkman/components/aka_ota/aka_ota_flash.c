// Partitions, otadata and image checks on the board. Only ota_0, ota_1 and
// otadata are ever written.
#include <string.h>

#include "aka_ota_flash.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_image_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_private/startup_internal.h"

#define SECTOR_BYTES 4096
// Right after the flash driver (130): the earlier the image marks itself, the
// less of the start-up can fail without a rollback (docs/ota.md).
#define TRIAL_INIT_PRIORITY 131

static const char *TAG = "ota";

// Set before the scheduler starts, read and cleared by the app afterwards.
static bool on_trial;

int aka_ota_flash_running_slot(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (running == NULL || running->subtype < ESP_PARTITION_SUBTYPE_APP_OTA_0
        || running->subtype >= ESP_PARTITION_SUBTYPE_APP_OTA_0 + AKA_OTA_SLOTS) {
        return AKA_OTA_SLOT_NONE;
    }
    return running->subtype - ESP_PARTITION_SUBTYPE_APP_OTA_0;
}

const esp_partition_t *aka_ota_flash_slot(int slot)
{
    if (slot < 0 || slot >= AKA_OTA_SLOTS) {
        return NULL;
    }
    return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0 + slot,
                                    NULL);
}

static const esp_partition_t *otadata_partition(void)
{
    return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, NULL);
}

esp_err_t aka_ota_flash_read_otadata(aka_otadata_t *out)
{
    const esp_partition_t *partition = otadata_partition();
    if (partition == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    for (int i = 0; i < AKA_OTADATA_ENTRIES; i++) {
        const esp_err_t err = esp_partition_read(partition, (size_t)i * SECTOR_BYTES,
                                                 &out->entry[i], sizeof(out->entry[i]));
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

esp_err_t aka_ota_flash_write_otadata(const aka_otadata_changes_t *changes)
{
    const esp_partition_t *partition = otadata_partition();
    if (partition == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    for (int i = 0; i < changes->count; i++) {
        const size_t offset = (size_t)changes->index[i] * SECTOR_BYTES;
        esp_err_t err = esp_partition_erase_range(partition, offset, SECTOR_BYTES);
        if (err == ESP_OK) {
            const aka_otadata_entry_t entry = changes->entry[i];
            err = esp_partition_write(partition, offset, &entry, sizeof(entry));
        }
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

// Before constructors and app_main, so that even an image that dies early goes
// back. Only the early log works here.
static void start_of_image(void)
{
    aka_otadata_t data;
    esp_err_t err = aka_ota_flash_read_otadata(&data);
    if (err != ESP_OK) {
        ESP_EARLY_LOGE(TAG, "otadata read rc=0x%x, no rollback for this start", (unsigned)err);
        return;
    }
    // Entries set aside to start the recovery app are given back at once.
    const aka_otadata_changes_t restored = aka_otadata_restore(&data);
    if (restored.count > 0) {
        err = aka_ota_flash_write_otadata(&restored);
        if (err != ESP_OK) {
            ESP_EARLY_LOGE(TAG, "otadata restore rc=0x%x", (unsigned)err);
            return;
        }
        data = aka_otadata_apply(data, &restored);
    }
    const aka_otadata_changes_t trial = aka_otadata_begin_trial(&data,
                                                                aka_ota_flash_running_slot());
    if (trial.count > 0) {
        err = aka_ota_flash_write_otadata(&trial);
        on_trial = err == ESP_OK;
        if (err != ESP_OK) {
            ESP_EARLY_LOGE(TAG, "otadata trial rc=0x%x, no rollback for this image", (unsigned)err);
        }
    }
}

ESP_SYSTEM_INIT_FN(aka_ota_trial, CORE, BIT(0), TRIAL_INIT_PRIORITY)
{
    start_of_image();
    return ESP_OK;
}

bool aka_ota_flash_on_trial(void)
{
    return on_trial;
}

esp_err_t aka_ota_flash_confirm(void)
{
    if (!on_trial) {
        return ESP_OK;
    }
    aka_otadata_t data;
    esp_err_t err = aka_ota_flash_read_otadata(&data);
    if (err == ESP_OK) {
        const aka_otadata_changes_t changes = aka_otadata_confirm(&data,
                                                                  aka_ota_flash_running_slot());
        err = aka_ota_flash_write_otadata(&changes);
    }
    if (err == ESP_OK) {
        on_trial = false;
    }
    return err;
}

bool aka_ota_flash_take_rollback(void)
{
    aka_otadata_t data;
    esp_err_t err = aka_ota_flash_read_otadata(&data);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "otadata rc=%s", esp_err_to_name(err));
        return false;
    }
    const aka_otadata_changes_t changes = aka_otadata_take_rollback(&data,
                                                                    aka_ota_flash_running_slot());
    if (changes.count == 0) {
        return false;
    }
    err = aka_ota_flash_write_otadata(&changes);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "otadata write rc=%s", esp_err_to_name(err));
    }
    return true;
}

esp_err_t aka_ota_flash_select_recovery(void)
{
    const esp_partition_t *factory =
        esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
    esp_app_desc_t description;
    if (factory == NULL || esp_ota_get_partition_description(factory, &description) != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }
    aka_otadata_t data;
    esp_err_t err = aka_ota_flash_read_otadata(&data);
    if (err != ESP_OK) {
        return err;
    }
    const aka_otadata_changes_t changes = aka_otadata_set_aside(&data,
                                                                aka_ota_flash_running_slot());
    return aka_ota_flash_write_otadata(&changes);
}
