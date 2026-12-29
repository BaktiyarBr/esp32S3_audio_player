// Pin map of the aka_walkman board (ESP32-S3-WROOM-2 N32R16V). Every GPIO
// number in the firmware comes from this file. GPIO35-37 belong to the octal
// PSRAM and must never be used (tools/check_pins.py enforces it).
//
// - The encoder push switch goes to the LTC2954 power controller and is seen
//   only on PIN_PWR_INT.
// - The four MX keys are two resistor ladders read by ADC: SW1 and SW2 on
//   PIN_KEYS_12_ADC (key ids MX1 and MX4), SW3 and SW4 on PIN_KEYS_34_ADC (MX2
//   and MX3).
// - SW6 is the chip reset and has no GPIO.
// - IO47 high turns the LCD backlight off.
// - PIN_KILL cuts the board power when driven low.
#pragma once

// Buttons, encoder, power
#define PIN_BOOT_KEY 0 // SW5 (BOOT): only for flashing, not a control
#define PIN_KEYS_12_ADC 4
#define PIN_KEYS_34_ADC 5
#define PIN_ENC_A 18
#define PIN_ENC_B 8
#define PIN_PWR_INT 17
#define PIN_KILL 41
#define PIN_RAIL_1V8 48

// I2C (fuel gauge, DAC through the level shifter)
#define PIN_I2C_SDA 1
#define PIN_I2C_SCL 2

// DAC and I2S
#define PIN_DAC_RST 6
#define PIN_I2S_DOUT 7
#define PIN_I2S_BCLK 15
#define PIN_I2S_LRCK 16

// Nokia 5110 LCD
#define PIN_LCD_RST 9
#define PIN_LCD_CE 10
#define PIN_LCD_DC 11
#define PIN_LCD_DIN 12
#define PIN_LCD_CLK 13
#define PIN_LCD_BL 47

// microSD (4-bit)
#define PIN_SD_CLK 38
#define PIN_SD_CMD 42
#define PIN_SD_D0 39
#define PIN_SD_D1 40
#define PIN_SD_D2 14
#define PIN_SD_D3 21

// Native USB (port J2) and UART console (CP2102N)
#define PIN_USB_DM 19
#define PIN_USB_DP 20
#define PIN_UART_TX 43
#define PIN_UART_RX 44
