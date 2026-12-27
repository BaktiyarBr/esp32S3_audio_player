// The port of aka_settings: NVS in RAM, no locks, events counted.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "aka_settings_port.h"
#include "fake_settings.h"

#define ENTRIES 64

typedef struct {
    char key[16];
    bool is_str;
    int32_t number;
    char text[512];
} entry_t;

fake_store_t fake_store;

static entry_t entries[ENTRIES];
static int count;

void fake_store_reset(void)
{
    memset(entries, 0, sizeof(entries));
    count = 0;
    memset(&fake_store, 0, sizeof(fake_store));
    fake_store.card_ready = true;
    snprintf(fake_store.queue_dir, sizeof(fake_store.queue_dir), "%s/aka-settings-XXXXXX",
             getenv("TMPDIR") != NULL ? getenv("TMPDIR") : "/tmp");
    if (mkdtemp(fake_store.queue_dir) == NULL) {
        abort();
    }
}

static entry_t *find(const char *key)
{
    for (int i = 0; i < count; i++) {
        if (strcmp(entries[i].key, key) == 0) {
            return &entries[i];
        }
    }
    return NULL;
}

static entry_t *slot(const char *key)
{
    entry_t *entry = find(key);
    if (entry == NULL) {
        if (count == ENTRIES || strlen(key) >= sizeof(entry->key)) {
            abort();
        }
        entry = &entries[count++];
        snprintf(entry->key, sizeof(entry->key), "%s", key);
    }
    return entry;
}

void fake_nvs_put_int(const char *key, int32_t value)
{
    entry_t *entry = slot(key);
    entry->is_str = false;
    entry->number = value;
}

void fake_nvs_put_str(const char *key, const char *value)
{
    entry_t *entry = slot(key);
    entry->is_str = true;
    snprintf(entry->text, sizeof(entry->text), "%s", value);
}

bool fake_nvs_has(const char *key)
{
    return find(key) != NULL;
}

void aka_settings_port_lock(aka_settings_lock_t lock)
{
    (void)lock;
}

void aka_settings_port_unlock(aka_settings_lock_t lock)
{
    (void)lock;
}

esp_err_t aka_settings_port_open(void)
{
    return fake_store.open_error;
}

static esp_err_t read_entry(const char *key, bool is_str, const entry_t **out)
{
    if (fake_store.read_error != ESP_OK) {
        return fake_store.read_error;
    }
    *out = find(key);
    if (*out == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    return (*out)->is_str == is_str ? ESP_OK : ESP_ERR_INVALID_STATE; // another type
}

esp_err_t aka_settings_port_read_int(const char *key, int32_t *out)
{
    const entry_t *entry = NULL;
    const esp_err_t err = read_entry(key, false, &entry);
    if (err == ESP_OK) {
        *out = entry->number;
    }
    return err;
}

esp_err_t aka_settings_port_read_str(const char *key, char *out, size_t size)
{
    const entry_t *entry = NULL;
    const esp_err_t err = read_entry(key, true, &entry);
    if (err == ESP_OK) {
        snprintf(out, size, "%s", entry->text);
    }
    return err;
}

static esp_err_t write_result(const char *key)
{
    if (fake_store.fail_key != NULL && strcmp(key, fake_store.fail_key) == 0
        && fake_store.fail_after-- <= 0) {
        return ESP_FAIL;
    }
    return fake_store.write_error;
}

esp_err_t aka_settings_port_write_int(const char *key, int32_t value)
{
    const esp_err_t err = write_result(key);
    if (err == ESP_OK) {
        fake_nvs_put_int(key, value);
    }
    return err;
}

esp_err_t aka_settings_port_write_str(const char *key, const char *value)
{
    const esp_err_t err = write_result(key);
    if (err == ESP_OK) {
        fake_nvs_put_str(key, value);
    }
    return err;
}

esp_err_t aka_settings_port_erase_all(void)
{
    if (fake_store.write_error == ESP_OK) {
        count = 0;
    }
    return fake_store.write_error;
}

void aka_settings_port_changed(const char *key)
{
    fake_store.events++;
    snprintf(fake_store.last_key, sizeof(fake_store.last_key), "%s", key);
}

const char *aka_settings_port_queue_dir(void)
{
    return fake_store.queue_dir;
}

bool aka_settings_port_card_ready(void)
{
    return fake_store.card_ready;
}

esp_err_t aka_settings_port_reboot(bool reset_first, void (*failed)(void))
{
    fake_store.reboots++;
    fake_store.reboot_reset_first = reset_first;
    fake_store.reboot_failed = failed;
    return ESP_OK;
}
