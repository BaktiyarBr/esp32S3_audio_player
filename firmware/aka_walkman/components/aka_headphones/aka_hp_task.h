// The one task of aka_headphones, which owns the plug state and the profiles:
// the console and the import screen ask it to do their work.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "aka_hp_store.h"
#include "esp_err.h"

#define AKA_HP_DIR AKA_SD_MOUNT_POINT "/.aka"
#define AKA_HP_PROFILES_FILE AKA_HP_DIR "/profiles.json"
#define AKA_HP_IMPORT_DIR AKA_HP_DIR "/profiles"
#define AKA_HP_ARG_BYTES 256

typedef enum {
    AKA_HP_CMD_STATUS,
    AKA_HP_CMD_MEASURE,
    AKA_HP_CMD_LIST,
    AKA_HP_CMD_USE,        // arg: the profile's name
    AKA_HP_CMD_OFF,
    AKA_HP_CMD_IMPORT,     // arg: the file
    AKA_HP_CMD_IMPORT_ALL, // every file in AKA_HP_IMPORT_DIR
} aka_hp_cmd_t;

// Runs the command in the headphones task, which prints what it has to say, and
// waits for it. `why` gets the reason of a failure. Not from the headphones task.
esp_err_t aka_hp_task_call(aka_hp_cmd_t cmd, const char *arg, char *why, size_t why_size);

typedef struct {
    bool running;
    bool done; // `err` and `result` are of the last run
    esp_err_t err;
    aka_hp_import_t result;
} aka_hp_import_state_t;

// For the import screen: starts an import of the folder and returns at once.
void aka_hp_task_import_start(void);
aka_hp_import_state_t aka_hp_task_import_state(void);
