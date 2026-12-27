// The board side: the OTA slots, the otadata partition and the signature check.
// Used by the player and the recovery app.
#pragma once

#include "aka_ota_image.h"
#include "aka_ota_slots.h"
#include "esp_partition.h"

// The slot (0 or 1) that is running, or AKA_OTA_SLOT_NONE in the recovery app.
int aka_ota_flash_running_slot(void);
const esp_partition_t *aka_ota_flash_slot(int slot);
esp_err_t aka_ota_flash_read_otadata(aka_otadata_t *out);
esp_err_t aka_ota_flash_write_otadata(const aka_otadata_changes_t *changes);

// Whether the running image is on trial: it may not overwrite the other slot,
// which is what it falls back to.
bool aka_ota_flash_on_trial(void);
// The running image has proven itself. Does nothing if it is not on trial.
esp_err_t aka_ota_flash_confirm(void);
// True once after a new image did not stay. `running` gets no say here: the
// caller logs "ota: rollback".
bool aka_ota_flash_take_rollback(void);
// Restarting after this starts the recovery app. ESP_ERR_NOT_FOUND if the
// factory partition holds no app, then nothing is changed.
esp_err_t aka_ota_flash_select_recovery(void);

// The slot holds an image that the bootloader can load. Reads all of it.
bool aka_ota_flash_slot_loadable(int slot);
// The target of an install into `slot`, with the built-in public key. `keep`
// is the slot to go back to if the new image does not stay.
aka_ota_target_t aka_ota_flash_target(int slot, int keep);
