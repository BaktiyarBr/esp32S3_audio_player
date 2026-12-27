# The screens of aka_wifi_ui.c, with stand-ins for the UI in the test.
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_wifi_ui.c")
foreach(other aka_lcd aka_mode aka_settings aka_ui)
    list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../${other}/include")
endforeach()
