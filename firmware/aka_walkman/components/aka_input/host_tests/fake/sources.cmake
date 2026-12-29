# Sources every aka_input host test links.
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_input_encoder.c"
    "${AKA_COMPONENT_DIR}/aka_input_engine.c"
    "${AKA_COMPONENT_DIR}/aka_input_keys.c"
    "${AKA_COMPONENT_DIR}/aka_input_lock.c"
    "${AKA_COMPONENT_DIR}/host_tests/fake/fake_port.c")
list(APPEND AKA_TEST_INCLUDES
    "${AKA_COMPONENT_DIR}/host_tests/fake"
    "${AKA_COMPONENT_DIR}/../aka_power/include")
