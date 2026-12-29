# The profile import screen on the real UI and display driver.
set(own_dir "${AKA_COMPONENT_DIR}")
set(components "${own_dir}/..")
set(AKA_COMPONENT_DIR "${components}/aka_ui")
include("${AKA_COMPONENT_DIR}/host_tests/fake/sources.cmake")
set(AKA_COMPONENT_DIR "${own_dir}")
list(APPEND AKA_TEST_SOURCES "${own_dir}/aka_hp_screen.c")
list(APPEND AKA_TEST_INCLUDES "${own_dir}" "${components}/aka_cs43131/include"
    "${components}/aka_dsp/include" "${components}/aka_ui"
    "${components}/aka_ui/include")
include("${components}/screens/aka_screen_library/host_tests/support/look_spy.cmake")
