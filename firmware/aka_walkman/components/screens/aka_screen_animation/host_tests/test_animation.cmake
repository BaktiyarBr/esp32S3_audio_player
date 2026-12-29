# The screen on the real UI and display driver, with the built-in frames.
set(screen_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${screen_dir}/../../aka_ui")
include("${AKA_COMPONENT_DIR}/host_tests/fake/sources.cmake")
set(AKA_COMPONENT_DIR "${screen_dir}")
list(APPEND AKA_TEST_SOURCES "${screen_dir}/aka_screen_animation.c")
list(APPEND AKA_TEST_INCLUDES "${screen_dir}/../../aka_ui" "${screen_dir}/../../aka_ui/include")
set_property(SOURCE "${screen_dir}/host_tests/test_animation.c" PROPERTY COMPILE_DEFINITIONS
    "FRAMES_FILE=\"${screen_dir}/animation.1bpp\"")
