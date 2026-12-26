// ESP-IDF version of the port layer.
#include "aka_cs43131_port.h"
#include "aka_i2c.h"
#include "board_pins.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define DAC_I2C_ADDRESS 0x30 // ADR tied to ground
#define I2C_TIMEOUT_MS 50

static const char *TAG = "cs43131";

static i2c_master_dev_handle_t device;
static StaticSemaphore_t lock_storage;
static SemaphoreHandle_t lock;

// Created before app_main so that the first callers cannot race for it.
__attribute__((constructor)) static void create_lock(void)
{
    lock = xSemaphoreCreateMutexStatic(&lock_storage);
}

void aka_cs43131_port_lock(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
}

void aka_cs43131_port_unlock(void)
{
    xSemaphoreGive(lock);
}

static esp_err_t configure_pins(void)
{
    static bool configured; // a second gpio_config() warns about a conflict
    if (configured) {
        return ESP_OK;
    }
    // The levels are set first, so that enabling the outputs cannot pulse them.
    esp_err_t err = gpio_set_level(PIN_DAC_RST, 0);
    if (err == ESP_OK) {
        err = gpio_set_level(PIN_RAIL_1V8, 0);
    }
    if (err != ESP_OK) {
        return err;
    }
    const gpio_config_t config = {
        .pin_bit_mask = (1ULL << PIN_DAC_RST) | (1ULL << PIN_RAIL_1V8),
        .mode = GPIO_MODE_OUTPUT,
    };
    err = gpio_config(&config);
    configured = err == ESP_OK;
    return err;
}

static esp_err_t add_device(void)
{
    if (device != NULL) {
        return ESP_OK;
    }
    i2c_master_bus_handle_t bus = aka_i2c_bus();
    if (bus == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = DAC_I2C_ADDRESS,
        .scl_speed_hz = AKA_I2C_HZ,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &config, &device);
    if (err != ESP_OK) {
        device = NULL;
    }
    return err;
}

esp_err_t aka_cs43131_port_open(void)
{
    esp_err_t err = configure_pins();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "pin config rc=%s", esp_err_to_name(err));
        return err;
    }
    err = add_device();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c add device rc=%s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t aka_cs43131_port_set_rail(bool on)
{
    return gpio_set_level(PIN_RAIL_1V8, on ? 1 : 0);
}

esp_err_t aka_cs43131_port_set_reset(bool asserted)
{
    return gpio_set_level(PIN_DAC_RST, asserted ? 0 : 1);
}

esp_err_t aka_cs43131_port_write(const uint8_t *data, size_t size)
{
    return i2c_master_transmit(device, data, size, I2C_TIMEOUT_MS);
}

esp_err_t aka_cs43131_port_read(uint8_t *data, size_t size)
{
    return i2c_master_receive(device, data, size, I2C_TIMEOUT_MS);
}

void aka_cs43131_port_delay_ms(uint32_t ms)
{
    // vTaskDelay(n) can return up to one tick early.
    vTaskDelay(pdMS_TO_TICKS(ms) + 1);
}

void aka_cs43131_port_delay_us(uint32_t us)
{
    esp_rom_delay_us(us);
}
