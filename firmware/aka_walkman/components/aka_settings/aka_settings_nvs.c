// The NVS side of the port. A partition that cannot be used is never erased
// here: the settings then read as defaults and are not kept.
#include "aka_settings_port.h"
#include "nvs.h"
#include "nvs_flash.h"

#define NAMESPACE "aka_settings"

// Both behind the store lock.
static nvs_handle_t handle;
static bool opened;

static esp_err_t not_found_of(esp_err_t err)
{
    return err == ESP_ERR_NVS_NOT_FOUND ? ESP_ERR_NOT_FOUND : err;
}

esp_err_t aka_settings_port_open(void)
{
    if (opened) {
        return ESP_OK;
    }
    esp_err_t err = nvs_flash_init();
    if (err == ESP_OK) {
        err = nvs_open(NAMESPACE, NVS_READWRITE, &handle);
    }
    opened = err == ESP_OK;
    return err;
}

esp_err_t aka_settings_port_read_int(const char *key, int32_t *out)
{
    return not_found_of(nvs_get_i32(handle, key, out));
}

esp_err_t aka_settings_port_read_str(const char *key, char *out, size_t size)
{
    size_t length = size;
    return not_found_of(nvs_get_str(handle, key, out, &length));
}

static esp_err_t commit(esp_err_t err)
{
    return err == ESP_OK ? nvs_commit(handle) : err;
}

esp_err_t aka_settings_port_write_int(const char *key, int32_t value)
{
    return commit(nvs_set_i32(handle, key, value));
}

esp_err_t aka_settings_port_write_str(const char *key, const char *value)
{
    return commit(nvs_set_str(handle, key, value));
}

esp_err_t aka_settings_port_erase_all(void)
{
    return commit(nvs_erase_all(handle));
}
