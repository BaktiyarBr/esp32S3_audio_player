list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_power_key.c"
    "${AKA_COMPONENT_DIR}/aka_power_off.c"
    "${AKA_COMPONENT_DIR}/host_tests/fake/fake_port.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/fake")
