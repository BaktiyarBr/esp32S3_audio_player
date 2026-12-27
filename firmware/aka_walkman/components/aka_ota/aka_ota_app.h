// The player's side of the update, shared by its console command and screen.
#pragma once

#include <stdbool.h>

#include "aka_ota_image.h"

// Who asked: it decides how a refusal is shown.
typedef enum {
    AKA_OTA_FROM_BOOT,
    AKA_OTA_FROM_CONSOLE,
    AKA_OTA_FROM_MENU,
} aka_ota_from_t;

// Installs in the update task and returns the result; after AKA_OTA_OK the
// player restarts shortly. `force` takes any version. For the console task.
aka_ota_result_t aka_ota_app_install(bool force);
// The same without waiting. For the menu.
void aka_ota_app_start_from_menu(void);
// Whether the update task is at work.
bool aka_ota_app_busy(void);
// The result of the last run for the screen, AKA_OTA_NO_FILE before any.
aka_ota_result_t aka_ota_app_last_result(void);
// Switches to the recovery app and restarts shortly. ESP_ERR_INVALID_STATE
// while the running image is on trial. For the console task.
esp_err_t aka_ota_app_recovery(void);
// This start follows a rollback (aka_ota_boot.c).
bool aka_ota_app_rolled_back(void);
