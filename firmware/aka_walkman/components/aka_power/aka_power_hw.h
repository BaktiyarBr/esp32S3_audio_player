// The pins and the gauge on the I2C bus, for the power task.
#pragma once

#include "aka_power_priv.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Makes PIN_PWR_INT an input. PIN_KILL is left alone: R39 holds it high and the
// only code that drives it is aka_power_port_cut().
esp_err_t aka_power_hw_key_init(void);
// Notifies the task on every edge of PIN_PWR_INT.
esp_err_t aka_power_hw_key_watch(TaskHandle_t task);
bool aka_power_hw_key_low(void);

esp_err_t aka_power_hw_gauge_init(void);
// An aka_power_read_fn for the gauge; context is unused.
esp_err_t aka_power_hw_gauge_read(void *context, uint8_t reg, uint8_t out[2]);
