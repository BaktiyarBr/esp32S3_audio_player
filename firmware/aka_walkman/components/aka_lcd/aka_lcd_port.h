// What the driver needs from the hardware. aka_lcd_port.c does it on the board,
// the host tests with a fake.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define AKA_LCD_BL_DUTY_BITS 10
#define AKA_LCD_BL_DUTY_MAX (1u << AKA_LCD_BL_DUTY_BITS) // the pin is high all the time

// Sets up SPI, the control pins and the backlight PWM (off), then resets the
// display. Logs what failed.
esp_err_t aka_lcd_port_init(void);
// One SPI transfer with D/C low (commands) or high (framebuffer bytes). Returns
// when the bytes are out. `size` is at most AKA_LCD_FB_BYTES.
esp_err_t aka_lcd_port_send(bool is_data, const uint8_t *bytes, size_t size);
// PWM of the backlight pin: `duty` of AKA_LCD_BL_DUTY_MAX is the high time.
esp_err_t aka_lcd_port_set_backlight_duty(uint32_t duty);
// Writes to the serial console as it is, without turning LF into CR LF.
esp_err_t aka_lcd_port_console_write(const char *text, size_t size);
int64_t aka_lcd_port_now_us(void);
// The driver's own lock. No other lock is ever taken while it is held.
void aka_lcd_port_lock(void);
void aka_lcd_port_unlock(void);
