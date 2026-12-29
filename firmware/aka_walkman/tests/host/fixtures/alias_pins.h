// Values that could hide a doubled or reserved GPIO: check_pins.py must reject
// them rather than skip them.
#pragma once

#define PIN_SD_CLK 38
#define PIN_LCD_BL PIN_SD_CLK
#define PIN_LCD_CE ((gpio_num_t)35)
