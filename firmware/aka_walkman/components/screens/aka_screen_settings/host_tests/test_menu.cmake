# The settings screen on the real UI and display driver, with the real settings
# on their fakes.
set(screen_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${screen_dir}/../../aka_ui")
include("${AKA_COMPONENT_DIR}/host_tests/fake/sources.cmake")
set(AKA_COMPONENT_DIR "${screen_dir}/../../aka_settings")
include("${AKA_COMPONENT_DIR}/host_tests/fake/sources.cmake")
set(AKA_COMPONENT_DIR "${screen_dir}")
list(APPEND AKA_TEST_SOURCES
    "${screen_dir}/aka_konami.c"
    "${screen_dir}/aka_screen_settings.c"
    "${screen_dir}/aka_screen_settings_values.c")
list(APPEND AKA_TEST_INCLUDES "${screen_dir}/../../aka_ui" "${screen_dir}/../../aka_ui/include")
