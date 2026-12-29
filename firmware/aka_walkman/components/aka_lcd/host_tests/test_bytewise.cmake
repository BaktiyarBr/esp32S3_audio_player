list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_lcd.c"
    "${AKA_COMPONENT_DIR}/aka_lcd_fb.c"
    "${AKA_COMPONENT_DIR}/aka_lcd_text.c"
    "${AKA_COMPONENT_DIR}/aka_lcd_font_data.c"
    "${AKA_COMPONENT_DIR}/aka_lcd_type.c"
    "${AKA_COMPONENT_DIR}/aka_lcd_type_data.c"
    "${AKA_COMPONENT_DIR}/host_tests/fake/fake_port.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/fake")
list(APPEND AKA_TEST_LIBS m)
