// Firmware update from the SD card. The player wires this up by itself (boot
// check, menu entry "Update", `ota` console command, rollback, MX1 for
// recovery); the recovery app calls aka_ota_run().
#pragma once

#include "aka_ota_image.h"

// Installs /sdcard/update/aka_walkman.bin into the slot that is not in use and
// logs the outcome ("ota: ..."). Blocks; needs a stack of 8 KB. It does not
// restart: after AKA_OTA_OK the caller does. `check_version` refuses an image
// that is not newer than the running one (the recovery app repairs, so it does
// not ask). `progress` may be NULL.
aka_ota_result_t aka_ota_run(bool check_version, void (*progress)(void *ctx, int percent),
                             void *ctx);

// Logs "ota: rollback" if the last new image did not stay. True if it did.
bool aka_ota_report_rollback(void);
