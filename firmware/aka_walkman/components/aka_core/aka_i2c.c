#include "aka_i2c.h"

#include "board_pins.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define GLITCH_IGNORE_CYCLES 7

static const char *TAG = "core";

static i2c_master_bus_handle_t bus;
static StaticSemaphore_t lock_storage;
static SemaphoreHandle_t lock;

// Created before app_main so that the first callers cannot race for it.
__attribute__((constructor)) static void create_lock(void)
{
    lock = xSemaphoreCreateMutexStatic(&lock_storage);
}

i2c_master_bus_handle_t aka_i2c_bus(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (bus == NULL) {
        const i2c_master_bus_config_t config = {
            .i2c_port = I2C_NUM_0,
            .sda_io_num = PIN_I2C_SDA,
            .scl_io_num = PIN_I2C_SCL,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = GLITCH_IGNORE_CYCLES,
            // The board has 5.1 kOhm pull-ups (R23, R24).
        };
        esp_err_t err = i2c_new_master_bus(&config, &bus);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "i2c bus init rc=%s", esp_err_to_name(err));
            bus = NULL;
        }
    }
    i2c_master_bus_handle_t result = bus;
    xSemaphoreGive(lock);
    return result;
}
