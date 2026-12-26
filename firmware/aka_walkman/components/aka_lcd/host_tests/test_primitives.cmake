list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_lcd_fb.c"
    "${AKA_COMPONENT_DIR}/aka_lcd_text.c"
    "${AKA_COMPONENT_DIR}/aka_lcd_font_data.c")
set_property(SOURCE "${test_file}" PROPERTY COMPILE_DEFINITIONS
    "AKA_GOLDEN_FILE=\"${PROJECT_ROOT}/tests/golden/lcd_primitives.txt\"")
