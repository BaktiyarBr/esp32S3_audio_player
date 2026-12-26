# Every test of this component: the engine on the fake port.
foreach(name control crc feed hooks i2s monitor ring tone)
    list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_audio_${name}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/host_tests/fake/fake_port.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/fake")
list(APPEND AKA_TEST_LIBS m)
