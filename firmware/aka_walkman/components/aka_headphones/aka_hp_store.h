// The profiles on the card. Plain C, tested on the host.
#pragma once

#include <stddef.h>

#include "aka_hp_profile.h"

// ESP_ERR_NOT_FOUND: there is no file (`out` is empty). Anything else but
// ESP_OK: it is there and cannot be used.
esp_err_t aka_hp_store_load(const char *file, aka_hp_list_t *out);
// Writes beside the file and renames; makes its folder if needed.
esp_err_t aka_hp_store_save(const char *file, const aka_hp_list_t *list);

typedef struct {
    size_t imported;
    size_t failed;
} aka_hp_import_t;

// Reads one ParametricEQ.txt into `list`, under the file's name.
esp_err_t aka_hp_store_import_file(const char *path, aka_hp_list_t *list);
// Every .txt in `dir`. ESP_ERR_NOT_FOUND: no such folder. A file that does not
// import is logged, counted and passed over.
esp_err_t aka_hp_store_import_dir(const char *dir, aka_hp_list_t *list, aka_hp_import_t *result);
