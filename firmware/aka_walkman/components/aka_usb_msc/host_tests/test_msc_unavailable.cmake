# The same session with CONFIG_AKA_USB_AVAILABLE=n.
list(PREPEND AKA_TEST_INCLUDES
    "${AKA_COMPONENT_DIR}/host_tests/test_msc_unavailable/include"
    "${AKA_COMPONENT_DIR}/host_tests/stubs")
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_msc_session.c")
