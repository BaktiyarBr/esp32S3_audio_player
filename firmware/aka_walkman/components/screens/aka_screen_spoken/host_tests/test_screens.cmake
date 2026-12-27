# The screens on fakes of the LCD, the UI and the component; the real list.
set(walkman "${AKA_COMPONENT_DIR}/../..")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/spoken_screens.c"
    "${walkman}/aka_ui/aka_ui_list.c")
list(APPEND AKA_TEST_INCLUDES
    "${walkman}/aka_codec/host_tests/stubs" # the fuller esp_err.h
    "${walkman}/aka_spoken/include"
    "${walkman}/aka_player/include"
    "${walkman}/aka_ui"
    "${walkman}/aka_ui/include"
    "${walkman}/aka_lcd"
    "${walkman}/aka_lcd/include"
    "${walkman}/aka_input/include")
