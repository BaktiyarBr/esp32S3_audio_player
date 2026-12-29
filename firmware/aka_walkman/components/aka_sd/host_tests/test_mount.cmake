list(PREPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/stubs")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_sd.c"
    "${AKA_COMPONENT_DIR}/aka_sd_read.c"
    "${AKA_COMPONENT_DIR}/aka_sd_events.c"
    "${AKA_COMPONENT_DIR}/host_tests/stubs/fake_events.c"
    "${AKA_COMPONENT_DIR}/host_tests/stubs/fake_port.c")
