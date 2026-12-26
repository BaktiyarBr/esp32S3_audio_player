// What the driver needs from the board: the DAC's I2C device, its two control
// pins, delays and a lock. The host tests replace this layer with a fake DAC.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

// Lock around every public driver call.
void aka_cs43131_port_lock(void);
void aka_cs43131_port_unlock(void);

// Configures both pins as outputs, DAC in reset and 1.8 V rail off, and adds
// the DAC to the I2C bus. Safe to call again.
esp_err_t aka_cs43131_port_open(void);

esp_err_t aka_cs43131_port_set_rail(bool on);
// true asserts reset (pin low).
esp_err_t aka_cs43131_port_set_reset(bool asserted);

// One I2C write or read transaction.
esp_err_t aka_cs43131_port_write(const uint8_t *data, size_t size);
esp_err_t aka_cs43131_port_read(uint8_t *data, size_t size);

// Waits at least this long.
void aka_cs43131_port_delay_ms(uint32_t ms);
void aka_cs43131_port_delay_us(uint32_t us);
