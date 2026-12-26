// Deliberately wrong pin map: check_pins.py must reject it.
#pragma once

#define PIN_I2C_SDA 1
#define PIN_I2C_SCL 1 // same GPIO as PIN_I2C_SDA
#define PIN_LCD_BL 36 // octal PSRAM
