// The list of paired devices and the last one, kept as two hidden settings, so
// that a factory reset forgets them too. The keys of each bond are NimBLE's own
// (in NVS); the stack drops those of a device that is not in this list when it
// starts.
#include <string.h>

#include "aka_ble_priv.h"
#include "aka_settings.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define BONDS_KEY "bt_bonds"
#define LAST_KEY "bt_last"

static const char *TAG = AKA_BLE_TAG;

AKA_SETTING(bt_bonds, STRING, "", 0, AKA_BLE_BONDS_TEXT_BYTES - 1, AKA_SETTING_SECRET);
AKA_SETTING(bt_last, STRING, "", 0, AKA_BLE_BOND_TEXT_BYTES - 1, AKA_SETTING_SECRET);

static SemaphoreHandle_t lock; // around each read and write of the list
static StaticSemaphore_t lock_memory;

__attribute__((constructor)) static void create_lock(void)
{
    lock = xSemaphoreCreateMutexStatic(&lock_memory);
}

static aka_ble_bonds_t load(void)
{
    char text[AKA_BLE_BONDS_TEXT_BYTES] = "";
    const esp_err_t err = aka_settings_get_str(BONDS_KEY, text, sizeof(text));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "paired list rc=%s", esp_err_to_name(err));
        text[0] = '\0';
    }
    return aka_ble_bonds_parse(text);
}

static esp_err_t save(const aka_ble_bonds_t *bonds)
{
    char text[AKA_BLE_BONDS_TEXT_BYTES];
    aka_ble_bonds_format(bonds, text);
    const esp_err_t err = aka_settings_set_str(BONDS_KEY, text);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "paired list not saved rc=%s", esp_err_to_name(err));
    }
    return err;
}

aka_ble_bonds_t aka_ble_store_bonds(void)
{
    (void)xSemaphoreTake(lock, portMAX_DELAY);
    const aka_ble_bonds_t bonds = load();
    (void)xSemaphoreGive(lock);
    return bonds;
}

void aka_ble_store_paired(const aka_ble_addr_t *addr, aka_ble_addr_t *evicted, bool *did_evict)
{
    (void)xSemaphoreTake(lock, portMAX_DELAY);
    const aka_ble_bonds_t bonds = aka_ble_bonds_add(load(), addr, evicted, did_evict);
    (void)save(&bonds); // logged there
    (void)xSemaphoreGive(lock);
}

esp_err_t aka_ble_store_remove(const aka_ble_addr_t *addr)
{
    (void)xSemaphoreTake(lock, portMAX_DELAY);
    const aka_ble_bonds_t before = load();
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (aka_ble_bonds_find(&before, addr) >= 0) {
        const aka_ble_bonds_t after = aka_ble_bonds_remove(before, addr);
        err = save(&after);
    }
    (void)xSemaphoreGive(lock);
    return err;
}

esp_err_t aka_ble_store_clear(void)
{
    const aka_ble_bonds_t none = {0};
    (void)xSemaphoreTake(lock, portMAX_DELAY);
    const esp_err_t err = save(&none);
    (void)xSemaphoreGive(lock);
    return err;
}

bool aka_ble_store_last(aka_ble_addr_t *addr)
{
    char text[AKA_BLE_BOND_TEXT_BYTES] = "";
    return aka_settings_get_str(LAST_KEY, text, sizeof(text)) == ESP_OK
           && aka_ble_bond_parse(text, addr);
}

void aka_ble_store_set_last(const aka_ble_addr_t *addr)
{
    aka_ble_addr_t before;
    if (aka_ble_store_last(&before) && aka_ble_addr_equal(&before, addr)) {
        return; // no write for the same device again
    }
    char text[AKA_BLE_BOND_TEXT_BYTES];
    aka_ble_bond_format(addr, text);
    const esp_err_t err = aka_settings_set_str(LAST_KEY, text);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "last device not saved rc=%s", esp_err_to_name(err));
    }
}
