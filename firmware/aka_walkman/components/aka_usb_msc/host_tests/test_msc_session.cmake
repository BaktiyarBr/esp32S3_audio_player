list(PREPEND AKA_TEST_INCLUDES
    "${AKA_COMPONENT_DIR}/host_tests/test_msc_session/include"
    "${AKA_COMPONENT_DIR}/host_tests/stubs")
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_msc_session.c")
