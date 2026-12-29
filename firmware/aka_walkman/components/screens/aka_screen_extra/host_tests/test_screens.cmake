# The screens on top of the real UI core, console and display driver.
set(AKA_EXTRA_DIR "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${PROJECT_ROOT}/components/aka_ui")
include("${AKA_COMPONENT_DIR}/host_tests/fake/sources.cmake")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_ui_console.c"
    "${PROJECT_ROOT}/components/aka_console/aka_console_exec.c"
    "${PROJECT_ROOT}/components/aka_console/aka_console_split.c")
list(APPEND AKA_TEST_INCLUDES
    "${AKA_COMPONENT_DIR}"
    "${AKA_COMPONENT_DIR}/include"
    "${PROJECT_ROOT}/components/aka_console"
    "${PROJECT_ROOT}/components/aka_console/include"
    "${PROJECT_ROOT}/components/aka_input/include")
set(AKA_COMPONENT_DIR "${AKA_EXTRA_DIR}")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_extra_bands.c"
    "${AKA_COMPONENT_DIR}/aka_extra_battery.c"
    "${AKA_COMPONENT_DIR}/aka_extra_console.c"
    "${AKA_COMPONENT_DIR}/aka_extra_keys.c"
    "${AKA_COMPONENT_DIR}/aka_extra_notices.c"
    "${AKA_COMPONENT_DIR}/aka_extra_progress.c"
    "${AKA_COMPONENT_DIR}/aka_extra_sources.c"
    "${AKA_COMPONENT_DIR}/aka_extra_splash.c"
    "${AKA_COMPONENT_DIR}/aka_extra_state.c"
    "${AKA_COMPONENT_DIR}/aka_extra_visualizer.c"
    "${AKA_COMPONENT_DIR}/aka_tape.c"
    "${AKA_COMPONENT_DIR}/host_tests/fake/fake_extra.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/fake" "${AKA_COMPONENT_DIR}/include")
