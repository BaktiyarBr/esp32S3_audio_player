idf_component_register(SRCS
        aka_lcd.c
        aka_lcd_console.c
        aka_lcd_fb.c
        aka_lcd_font_data.c
        aka_lcd_port.c
        aka_lcd_text.c
        aka_lcd_type.c
        aka_lcd_type_data.c
    INCLUDE_DIRS include
    PRIV_REQUIRES aka_console aka_core esp_driver_gpio esp_driver_ledc esp_driver_spi
        esp_driver_uart esp_timer)

# The screens of the looks are drawn at the clock aka_pm leaves an idle player
# (80 MHz), within 20 ms: -Og is too slow for that.
set_source_files_properties(aka_lcd_type.c PROPERTIES COMPILE_OPTIONS -O2)
