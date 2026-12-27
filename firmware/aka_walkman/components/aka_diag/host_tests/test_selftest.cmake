# The self-test with fake hardware; the fuel gauge is read by the real driver
# code of aka_power from a fake bus.
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_diag_selftest.c"
    "${PROJECT_ROOT}/components/aka_power/aka_power_gauge.c"
    "${PROJECT_ROOT}/components/aka_power/aka_power_battery.c")
list(APPEND AKA_TEST_INCLUDES
    "${PROJECT_ROOT}/components/aka_power"
    "${PROJECT_ROOT}/components/aka_power/include")
list(PREPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/stubs")
