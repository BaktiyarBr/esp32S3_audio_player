# Sources every aka_ui host test links: the UI, its screens and the real display
# driver with a fake port.
set(AKA_LCD_DIR "${AKA_COMPONENT_DIR}/../aka_lcd")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_look.c"
    "${AKA_COMPONENT_DIR}/aka_look_icons.c"
    "${AKA_COMPONENT_DIR}/aka_look_rows.c"
    "${AKA_COMPONENT_DIR}/aka_ui_api.c"
    "${AKA_COMPONENT_DIR}/aka_ui_core.c"
    "${AKA_COMPONENT_DIR}/aka_ui_icons.c"
    "${AKA_COMPONENT_DIR}/aka_ui_list.c"
    "${AKA_COMPONENT_DIR}/aka_ui_marquee.c"
    "${AKA_COMPONENT_DIR}/aka_ui_overlay.c"
    "${AKA_COMPONENT_DIR}/aka_ui_registry.c"
    "${AKA_COMPONENT_DIR}/aka_ui_status.c"
    "${AKA_COMPONENT_DIR}/aka_ui_text.c"
    "${AKA_COMPONENT_DIR}/screens/demo.c"
    "${AKA_COMPONENT_DIR}/screens/menu.c"
    "${AKA_COMPONENT_DIR}/host_tests/fake/fake_ui.c"
    "${AKA_LCD_DIR}/aka_lcd.c"
    "${AKA_LCD_DIR}/aka_lcd_fb.c"
    "${AKA_LCD_DIR}/aka_lcd_text.c"
    "${AKA_LCD_DIR}/aka_lcd_type.c"
    "${AKA_LCD_DIR}/aka_lcd_type_data.c"
    "${AKA_LCD_DIR}/aka_lcd_font_data.c"
    "${AKA_LCD_DIR}/host_tests/fake/fake_port.c")
list(APPEND AKA_TEST_INCLUDES
    "${AKA_COMPONENT_DIR}/host_tests/fake"
    "${AKA_LCD_DIR}"
    "${AKA_LCD_DIR}/include"
    "${AKA_LCD_DIR}/host_tests/fake")
set_property(SOURCE "${AKA_COMPONENT_DIR}/host_tests/fake/fake_ui.c" PROPERTY COMPILE_DEFINITIONS
    "AKA_GOLDEN_DIR=\"${PROJECT_ROOT}/tests/golden\"")
list(APPEND AKA_TEST_LIBS m)
