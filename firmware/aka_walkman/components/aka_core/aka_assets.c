// Mounts the LittleFS partition "assets", built from the project's assets/.
#include <dirent.h>
#include <stdio.h>
#include <string.h>

#include "aka_core_priv.h"
#include "esp_littlefs.h"
#include "esp_log.h"

#define ASSETS_PATH "/assets"
#define ASSETS_PARTITION "assets"
#define PATH_MAX_LEN 256

static const char *TAG = "core";

// Returns the number of files under path, or -1 if a folder cannot be read.
static int count_files(const char *path)
{
    DIR *dir = opendir(path);
    if (dir == NULL) {
        return -1;
    }
    int count = 0;
    const struct dirent *entry;
    while (count >= 0 && (entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (entry->d_type != DT_DIR) {
            count++;
            continue;
        }
        char child[PATH_MAX_LEN];
        int length = snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
        int below = length < (int)sizeof(child) ? count_files(child) : -1;
        count = below < 0 ? -1 : count + below;
    }
    closedir(dir);
    return count;
}

esp_err_t aka_assets_mount(void)
{
    const esp_vfs_littlefs_conf_t config = {
        .base_path = ASSETS_PATH,
        .partition_label = ASSETS_PARTITION,
    };
    esp_err_t err = esp_vfs_littlefs_register(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "assets mount rc=%s", esp_err_to_name(err));
        return err;
    }
    int files = count_files(ASSETS_PATH);
    if (files < 0) {
        ESP_LOGE(TAG, "assets cannot be listed");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "assets mounted files=%d", files);
    return ESP_OK;
}
