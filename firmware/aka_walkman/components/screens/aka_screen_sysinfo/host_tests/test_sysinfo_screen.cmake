# The system information screen on the real UI and display driver; aka_diag is
# faked in the test.
set(screen_dir "${AKA_COMPONENT_DIR}")
set(components "${screen_dir}/../..")
set(AKA_COMPONENT_DIR "${components}/aka_ui")
include("${AKA_COMPONENT_DIR}/host_tests/fake/sources.cmake")
set(AKA_COMPONENT_DIR "${screen_dir}")
list(APPEND AKA_TEST_SOURCES "${screen_dir}/aka_screen_sysinfo.c")
list(APPEND AKA_TEST_INCLUDES "${components}/aka_diag/include" "${components}/aka_ui"
    "${components}/aka_ui/include")
include("${components}/screens/aka_screen_library/host_tests/support/look_spy.cmake")
