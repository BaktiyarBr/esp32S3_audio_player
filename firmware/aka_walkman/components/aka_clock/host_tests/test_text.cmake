list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_clock_list.c"
    "${AKA_COMPONENT_DIR}/aka_clock_parse.c"
    "${AKA_COMPONENT_DIR}/aka_clock_tone.c")
list(APPEND AKA_TEST_INCLUDES
    "${AKA_COMPONENT_DIR}/../aka_codec/include"
    "${AKA_COMPONENT_DIR}/../aka_codec/host_tests/stubs")
list(APPEND AKA_TEST_LIBS m)
