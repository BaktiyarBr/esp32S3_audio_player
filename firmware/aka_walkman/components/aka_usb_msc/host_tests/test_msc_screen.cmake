# The USB storage screens on the real UI and display driver.
set(own_dir "${AKA_COMPONENT_DIR}")
set(components "${own_dir}/..")
set(AKA_COMPONENT_DIR "${components}/aka_ui")
include("${AKA_COMPONENT_DIR}/host_tests/fake/sources.cmake")
set(AKA_COMPONENT_DIR "${own_dir}")
list(APPEND AKA_TEST_SOURCES "${own_dir}/aka_msc_screen.c")
list(APPEND AKA_TEST_INCLUDES "${own_dir}/host_tests/stubs_screen" "${own_dir}"
    "${components}/screens/aka_screen_extra" "${components}/screens/aka_screen_extra/include"
    "${components}/aka_mode/include" "${components}/aka_ui" "${components}/aka_ui/include")
list(APPEND AKA_TEST_INCLUDES "${components}/aka_power/include" "${components}/aka_wifi/include"
    "${components}/aka_ble/include" "${components}/aka_sd/include")
include("${components}/screens/aka_screen_library/host_tests/support/look_spy.cmake")
