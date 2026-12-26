list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_power_battery.c"
    "${AKA_COMPONENT_DIR}/aka_power_gauge.c"
    "${AKA_COMPONENT_DIR}/aka_power_monitor.c"
    "${AKA_COMPONENT_DIR}/host_tests/fake/fake_gauge.c"
    "${AKA_COMPONENT_DIR}/host_tests/fake/fake_port.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/fake")
list(APPEND AKA_TEST_LIBS m)
