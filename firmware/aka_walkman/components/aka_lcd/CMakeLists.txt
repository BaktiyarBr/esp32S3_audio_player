idf_component_register(SRCS
        aka_lcd.c
        aka_lcd_console.c
        aka_lcd_fb.c
        aka_lcd_font_data.c
        aka_lcd_port.c
        aka_lcd_text.c
    INCLUDE_DIRS include
    PRIV_REQUIRES aka_console aka_core esp_driver_gpio esp_driver_ledc esp_driver_spi
        esp_driver_uart esp_timer)
