# The alarm screens on the real UI and display driver, over a fake aka_clock.
set(screen_dir "${AKA_COMPONENT_DIR}")
set(components "${screen_dir}/../..")
set(AKA_COMPONENT_DIR "${components}/aka_ui")
include("${AKA_COMPONENT_DIR}/host_tests/fake/sources.cmake")
set(AKA_COMPONENT_DIR "${screen_dir}")
list(APPEND AKA_TEST_SOURCES
    "${screen_dir}/aka_screen_alarm.c"
    "${screen_dir}/aka_screen_sleep.c")
list(APPEND AKA_TEST_INCLUDES "${screen_dir}" "${components}/aka_clock/include"
    "${components}/aka_codec/host_tests/stubs" "${components}/aka_ui"
    "${components}/aka_ui/include")
include("${components}/screens/aka_screen_library/host_tests/support/look_spy.cmake")
