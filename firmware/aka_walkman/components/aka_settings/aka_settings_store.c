// The values: read from NVS on first use, kept in RAM, written through. Plain
// C, tested on the host.
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_settings_port.h"
#include "aka_settings_priv.h"
#include "esp_log.h"

#define TAG AKA_SETTINGS_TAG
#define HIDDEN "***"

static void lock(void)
{
    aka_settings_port_lock(AKA_SETTINGS_LOCK_STORE);
}

static void unlock(void)
{
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_STORE);
}

static esp_err_t nvs_failed(const char *what, const char *key, esp_err_t err)
{
    ESP_LOGE(TAG, "nvs error");
    ESP_LOGE(TAG, "%s key=%s rc=%s", what, key, esp_err_to_name(err));
    return err;
}

// Every node is one of the store's own to change.
static aka_setting_t *node(const char *key)
{
    return (aka_setting_t *)aka_settings_find(key);
}

static bool in_range(const aka_setting_t *setting, int64_t value)
{
    return value >= setting->min && value <= setting->max;
}

static bool fits(const aka_setting_t *setting, const char *text)
{
    const size_t length = strnlen(text, AKA_SETTING_STRING_MAX + 1);
    return length <= AKA_SETTING_STRING_MAX && in_range(setting, (int64_t)length);
}

// Keeps a copy of `text`. Lock held.
static bool keep_text(aka_setting_t *setting, const char *text)
{
    char *copy = strdup(text);
    if (copy == NULL) {
        return false;
    }
    free(setting->text);
    setting->text = copy;
    return true;
}

// What NVS holds, or the default. Lock held.
static void load_int(aka_setting_t *setting, esp_err_t opened)
{
    int32_t value = 0;
    setting->value = setting->def_int;
    if (opened != ESP_OK) {
        return;
    }
    const esp_err_t err = aka_settings_port_read_int(setting->key, &value);
    if (err == ESP_OK && in_range(setting, value)) {
        setting->value = value;
    } else if (err == ESP_OK) {
        ESP_LOGW(TAG, "bad value key=%s", setting->key);
    } else if (err != ESP_ERR_NOT_FOUND) {
        nvs_failed("read", setting->key, err);
    }
}

// Lock held.
static void load_str(aka_setting_t *setting, esp_err_t opened)
{
    static char text[AKA_SETTING_TEXT_MAX]; // behind the lock
    if (!keep_text(setting, setting->def_str) || opened != ESP_OK) {
        return;
    }
    const esp_err_t err = aka_settings_port_read_str(setting->key, text, sizeof(text));
    if (err == ESP_OK && fits(setting, text)) {
        (void)keep_text(setting, text); // without memory the default stays
    } else if (err == ESP_OK) {
        ESP_LOGW(TAG, "bad value key=%s", setting->key);
    } else if (err != ESP_ERR_NOT_FOUND) {
        nvs_failed("read", setting->key, err);
    }
}

static esp_err_t open_nvs(void)
{
    const esp_err_t err = aka_settings_port_open();
    if (err != ESP_OK) {
        nvs_failed("open", "-", err);
    }
    return err;
}

// Lock held.
static void load(aka_setting_t *setting)
{
    if (setting->loaded) {
        return;
    }
    const esp_err_t opened = open_nvs();
    if (setting->type == AKA_SETTING_STRING) {
        load_str(setting, opened);
    } else {
        load_int(setting, opened);
    }
    setting->loaded = true;
}

esp_err_t aka_settings_get_int(const char *key, int32_t *out)
{
    aka_setting_t *setting = node(key);
    if (setting == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    if (setting->type == AKA_SETTING_STRING || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    load(setting);
    *out = setting->value;
    unlock();
    return ESP_OK;
}

int32_t aka_settings_int(const char *key, int32_t fallback)
{
    int32_t value = fallback;
    return aka_settings_get_int(key, &value) == ESP_OK ? value : fallback;
}

esp_err_t aka_settings_get_str(const char *key, char *out, size_t size)
{
    aka_setting_t *setting = node(key);
    if (setting == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    if (setting->type != AKA_SETTING_STRING || out == NULL || size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    load(setting);
    const int length = snprintf(out, size, "%s", setting->text != NULL ? setting->text : "");
    unlock();
    return length >= 0 && (size_t)length < size ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

// Stores a number and says so. A value that is already there is not written
// again and, without `announce`, not announced.
static esp_err_t put_int(const char *key, int32_t value, bool announce)
{
    aka_setting_t *setting = node(key);
    if (setting == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    if (setting->type == AKA_SETTING_STRING || !in_range(setting, value)) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    load(setting);
    const bool changed = setting->value != value;
    setting->value = value;
    esp_err_t err = open_nvs();
    if (err == ESP_OK) {
        err = aka_settings_port_write_int(setting->key, value);
        err = err == ESP_OK ? err : nvs_failed("write", setting->key, err);
    }
    unlock();
    if (announce || changed) {
        aka_settings_port_changed(setting->key);
    }
    return err;
}

static esp_err_t put_str(const char *key, const char *value, bool announce)
{
    aka_setting_t *setting = node(key);
    if (setting == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    if (setting->type != AKA_SETTING_STRING || value == NULL || !fits(setting, value)) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    load(setting);
    const bool changed = setting->text == NULL || strcmp(setting->text, value) != 0;
    esp_err_t err = ESP_OK;
    if (changed && !keep_text(setting, value)) {
        err = ESP_ERR_NO_MEM;
    }
    if (err == ESP_OK) {
        err = open_nvs();
    }
    if (err == ESP_OK) {
        err = aka_settings_port_write_str(setting->key, value);
        err = err == ESP_OK ? err : nvs_failed("write", setting->key, err);
    }
    unlock();
    if (announce || changed) {
        aka_settings_port_changed(setting->key);
    }
    return err;
}

esp_err_t aka_settings_record_int(const char *key, int32_t value)
{
    return put_int(key, value, false);
}

esp_err_t aka_settings_record_str(const char *key, const char *value)
{
    return put_str(key, value, false);
}

// A set that was accepted takes effect, even when NVS could not take it.
static esp_err_t acted_on(const char *key, esp_err_t err)
{
    if (err != ESP_ERR_NOT_FOUND && err != ESP_ERR_INVALID_ARG) {
        aka_settings_builtin_changed(key);
    }
    return err;
}

esp_err_t aka_settings_set_int(const char *key, int32_t value)
{
    aka_settings_port_lock(AKA_SETTINGS_LOCK_CONTROL);
    const esp_err_t err = acted_on(key, put_int(key, value, true));
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_CONTROL);
    return err;
}

esp_err_t aka_settings_set_str(const char *key, const char *value)
{
    if (key != NULL && value != NULL && !aka_settings_builtin_accepts(key, value)) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_settings_port_lock(AKA_SETTINGS_LOCK_CONTROL);
    const esp_err_t err = acted_on(key, put_str(key, value, true));
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_CONTROL);
    return err;
}

static bool parse_int(const aka_setting_t *setting, const char *text, int32_t *out)
{
    const bool is_bool = setting->type == AKA_SETTING_BOOL;
    if (is_bool && (strcmp(text, "on") == 0 || strcmp(text, "off") == 0)) {
        *out = strcmp(text, "on") == 0;
        return true;
    }
    char *end = NULL;
    errno = 0;
    const long long number = strtoll(text, &end, 10);
    if (end == text || *end != '\0' || errno != 0 || number < INT32_MIN || number > INT32_MAX) {
        return false;
    }
    *out = (int32_t)number;
    return true;
}

esp_err_t aka_settings_set_text(const char *key, const char *text)
{
    const aka_setting_t *setting = aka_settings_find(key);
    if (setting == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    if (text == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (setting->type == AKA_SETTING_STRING) {
        return aka_settings_set_str(key, text);
    }
    int32_t value = 0;
    return parse_int(setting, text, &value) ? aka_settings_set_int(key, value)
                                            : ESP_ERR_INVALID_ARG;
}

esp_err_t aka_settings_show(const char *key, char *out, size_t size)
{
    aka_setting_t *setting = node(key);
    if (setting == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    if (out == NULL || size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    load(setting);
    const char *text = setting->text != NULL ? setting->text : "";
    const bool set = setting->type != AKA_SETTING_STRING || text[0] != '\0';
    if ((setting->flags & AKA_SETTING_SECRET) && set) {
        snprintf(out, size, "%s", HIDDEN);
    } else if (setting->type == AKA_SETTING_STRING) {
        snprintf(out, size, "%s", text);
    } else {
        snprintf(out, size, "%" PRId32, setting->value);
    }
    unlock();
    return ESP_OK;
}

void aka_settings_store_reset(void)
{
    lock();
    for (const char *key = aka_settings_next_key(NULL); key != NULL;
         key = aka_settings_next_key(key)) {
        aka_setting_t *setting = node(key);
        setting->loaded = false;
        free(setting->text);
        setting->text = NULL;
    }
    unlock();
}

esp_err_t aka_settings_reset(void)
{
    aka_settings_port_lock(AKA_SETTINGS_LOCK_CONTROL);
    aka_settings_state_stop();
    lock();
    esp_err_t err = open_nvs();
    if (err == ESP_OK) {
        err = aka_settings_port_erase_all();
        err = err == ESP_OK ? err : nvs_failed("erase", "-", err);
    }
    unlock();
    // The settings are what a restart goes by: without them a queue file that
    // stays behind is not resumed.
    const esp_err_t removed = err == ESP_OK ? aka_settings_state_erase() : ESP_OK;
    if (removed != ESP_OK) {
        ESP_LOGW(TAG, "queue not removed rc=%s", esp_err_to_name(removed));
    }
    if (err != ESP_OK) {
        aka_settings_state_allow(); // nothing was lost: go on saving
    }
    ESP_LOGI(TAG, "reset rc=%s", esp_err_to_name(err));
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_CONTROL);
    return err;
}

esp_err_t aka_settings_reboot(void)
{
    return aka_settings_port_reboot(false, NULL);
}

esp_err_t aka_settings_request_reset(void (*failed)(void))
{
    return aka_settings_port_reboot(true, failed);
}
