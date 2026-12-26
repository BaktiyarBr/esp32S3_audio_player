// Path helper. Plain C so the host tests run it unchanged.
#include <stdio.h>
#include <string.h>

#include "aka_sd.h"

// FatFs takes both as separators, so both can smuggle in a "..".
static bool is_separator(char c)
{
    return c == '/' || c == '\\';
}

static bool has_dot_dot_segment(const char *path)
{
    for (const char *start = path; *start != '\0';) {
        size_t length = strcspn(start, "/\\");
        if (length == 2 && start[0] == '.' && start[1] == '.') {
            return true;
        }
        start += length;
        while (is_separator(*start)) {
            start++;
        }
    }
    return false;
}

esp_err_t aka_sd_join(char *out, size_t out_size, const char *path)
{
    if (out == NULL || path == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    while (is_separator(*path)) {
        path++;
    }
    if (*path == '\0' || has_dot_dot_segment(path)) {
        return ESP_ERR_INVALID_ARG;
    }

    const size_t length = strlen(AKA_SD_MOUNT_POINT "/") + strlen(path);
    if (length > AKA_SD_PATH_MAX || length >= out_size) {
        return ESP_ERR_INVALID_SIZE;
    }
    snprintf(out, out_size, "%s/%s", AKA_SD_MOUNT_POINT, path);
    return ESP_OK;
}
