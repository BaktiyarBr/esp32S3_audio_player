list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_clock_core.c"
    "${AKA_COMPONENT_DIR}/aka_clock_ring.c"
    "${AKA_COMPONENT_DIR}/aka_clock_sleep.c"
    "${AKA_COMPONENT_DIR}/aka_clock_parse.c"
    "${AKA_COMPONENT_DIR}/aka_clock_time.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/test_engine")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../aka_codec/host_tests/stubs")
