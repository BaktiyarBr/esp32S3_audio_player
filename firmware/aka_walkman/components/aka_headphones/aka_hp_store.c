#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "aka_hp_store.h"
#include "esp_log.h"

#define PATH_BYTES 320

static const char *TAG = "hp";

// The whole file as a text the caller frees. A file with a zero byte in it is
// not text.
static esp_err_t read_text(const char *path, size_t max, char **out)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    }
    esp_err_t err = ESP_OK;
    long size = 0;
    if (fseek(file, 0, SEEK_END) != 0 || (size = ftell(file)) < 0
        || fseek(file, 0, SEEK_SET) != 0) {
        err = ESP_FAIL;
    } else if ((size_t)size > max) {
        err = ESP_ERR_NO_MEM;
    }
    char *text = err == ESP_OK ? malloc((size_t)size + 1) : NULL;
    if (err == ESP_OK && text == NULL) {
        err = ESP_ERR_NO_MEM;
    }
    if (err == ESP_OK && fread(text, 1, (size_t)size, file) != (size_t)size) {
        err = ESP_FAIL;
    }
    fclose(file);
    if (err == ESP_OK) {
        text[size] = '\0';
        err = strlen(text) == (size_t)size ? ESP_OK : ESP_ERR_INVALID_ARG;
    }
    if (err != ESP_OK) {
        free(text);
        return err;
    }
    *out = text;
    return ESP_OK;
}

esp_err_t aka_hp_store_load(const char *file, aka_hp_list_t *out)
{
    out->count = 0;
    out->lossy = false;
    char *text = NULL;
    esp_err_t err = read_text(file, AKA_HP_JSON_MAX_BYTES, &text);
    if (err == ESP_OK) {
        err = aka_hp_profiles_parse(text, out);
        free(text);
    }
    return err;
}

static void make_folder_of(const char *file)
{
    char folder[PATH_BYTES];
    const char *slash = strrchr(file, '/');
    if (slash == NULL || slash == file || (size_t)(slash - file) >= sizeof(folder)) {
        return;
    }
    memcpy(folder, file, (size_t)(slash - file));
    folder[slash - file] = '\0';
    (void)mkdir(folder, 0775); // there already, or the open below fails
}

esp_err_t aka_hp_store_save(const char *file, const aka_hp_list_t *list)
{
    char temporary[PATH_BYTES];
    if (snprintf(temporary, sizeof(temporary), "%s.tmp", file) >= (int)sizeof(temporary)) {
        return ESP_ERR_INVALID_ARG;
    }
    char *text = malloc(AKA_HP_JSON_MAX_BYTES);
    if (text == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = aka_hp_profiles_print(list, text, AKA_HP_JSON_MAX_BYTES);
    FILE *out = NULL;
    if (err == ESP_OK) {
        make_folder_of(file);
        out = fopen(temporary, "wb");
        err = out != NULL ? ESP_OK : ESP_FAIL;
    }
    if (out != NULL) {
        const size_t length = strlen(text);
        const bool written = fwrite(text, 1, length, out) == length;
        err = fclose(out) == 0 && written ? ESP_OK : ESP_FAIL;
    }
    free(text);
    if (err == ESP_OK) {
        (void)remove(file); // FAT does not rename over a file
        err = rename(temporary, file) == 0 ? ESP_OK : ESP_FAIL;
    }
    return err;
}

esp_err_t aka_hp_store_import_file(const char *path, aka_hp_list_t *list)
{
    char name[AKA_HP_NAME_BYTES];
    esp_err_t err = aka_hp_name_of_path(path, name, sizeof(name));
    char *text = NULL;
    if (err == ESP_OK) {
        err = read_text(path, AKA_HP_AUTOEQ_MAX_BYTES, &text);
    }
    aka_hp_profile_t profile;
    if (err == ESP_OK) {
        err = aka_hp_autoeq_parse(text, name, &profile);
    }
    free(text);
    if (err == ESP_OK) {
        err = aka_hp_list_put(list, &profile);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "import %s failed rc=%s", path, esp_err_to_name(err));
    }
    return err;
}

static bool is_text_file(const char *name)
{
    const size_t length = strlen(name);
    return name[0] != '.' && length > 4 && strcasecmp(name + length - 4, ".txt") == 0;
}

esp_err_t aka_hp_store_import_dir(const char *dir, aka_hp_list_t *list, aka_hp_import_t *result)
{
    *result = (aka_hp_import_t){0};
    DIR *folder = opendir(dir);
    if (folder == NULL) {
        return errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    }
    const struct dirent *entry;
    while ((entry = readdir(folder)) != NULL) {
        if (!is_text_file(entry->d_name)) {
            continue;
        }
        char path[PATH_BYTES];
        if (snprintf(path, sizeof(path), "%s/%s", dir, entry->d_name) < (int)sizeof(path)
            && aka_hp_store_import_file(path, list) == ESP_OK) {
            result->imported++;
        } else {
            result->failed++;
        }
    }
    closedir(folder);
    return ESP_OK;
}
