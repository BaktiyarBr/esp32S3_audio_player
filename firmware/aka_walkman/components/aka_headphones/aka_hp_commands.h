// What the commands do, and the profile half of the port. In the headphones
// task only.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_hp_logic.h"
#include "aka_hp_task.h"

// Allocates the profile list. ESP_ERR_NO_MEM without memory.
esp_err_t aka_hp_commands_init(void);
esp_err_t aka_hp_command(aka_hp_logic_t *hp, aka_hp_cmd_t cmd, const char *arg, uint32_t now_ms,
                         char *why, size_t why_size);
// Every file in AKA_HP_IMPORT_DIR, for AKA_HP_CMD_IMPORT_ALL.
esp_err_t aka_hp_command_import_all(aka_hp_import_t *result, char *why, size_t why_size);
