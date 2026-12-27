list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_clock_console.c"
    "${AKA_COMPONENT_DIR}/aka_clock_parse.c"
    "${AKA_COMPONENT_DIR}/aka_clock_time.c")
list(APPEND AKA_TEST_INCLUDES
    "${AKA_COMPONENT_DIR}/../aka_console/include"
    "${AKA_COMPONENT_DIR}/../aka_settings/include"
    "${AKA_COMPONENT_DIR}/../aka_codec/host_tests/stubs")
