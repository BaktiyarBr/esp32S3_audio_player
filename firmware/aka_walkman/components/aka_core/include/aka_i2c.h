// The one I2C bus of the board (PIN_I2C_SDA, PIN_I2C_SCL), shared by all
// drivers.
#pragma once

#include "driver/i2c_master.h"

// Clock to put in every i2c_device_config_t.scl_speed_hz on this bus.
#define AKA_I2C_HZ 400000

// Creates the bus on first use. Returns NULL (and logs) if that fails.
i2c_master_bus_handle_t aka_i2c_bus(void);
