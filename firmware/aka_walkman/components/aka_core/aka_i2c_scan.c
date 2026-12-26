// Debug aid: list the devices that answer on the I2C bus.
#include "aka_core_priv.h"
#include "aka_i2c.h"
#include "esp_log.h"

#define FIRST_ADDRESS 0x08
#define LAST_ADDRESS 0x77
#define PROBE_TIMEOUT_MS 50

static const char *TAG = "core";

esp_err_t aka_i2c_scan(void)
{
    i2c_master_bus_handle_t bus = aka_i2c_bus();
    if (bus == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    ESP_LOGI(TAG, "i2c scan");
    for (uint16_t address = FIRST_ADDRESS; address <= LAST_ADDRESS; address++) {
        esp_err_t err = i2c_master_probe(bus, address, PROBE_TIMEOUT_MS);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "i2c scan found 0x%02x", address);
        } else if (err != ESP_ERR_NOT_FOUND) {
            ESP_LOGE(TAG, "i2c scan stopped at 0x%02x rc=%s", address, esp_err_to_name(err));
            return err;
        }
    }
    return ESP_OK;
}
