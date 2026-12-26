include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
set(audio_dir "${AKA_COMPONENT_DIR}/../aka_audio")
# The real engine on its own fake port; the DAC and this component's port are
# faked in the test.
foreach(name control crc feed hooks i2s monitor ring tone)
    list(APPEND AKA_TEST_SOURCES "${audio_dir}/aka_audio_${name}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${audio_dir}/host_tests/fake/fake_port.c"
     "${AKA_COMPONENT_DIR}/aka_dsd_output.c" "${AKA_COMPONENT_DIR}/aka_dsd_play.c")
list(APPEND AKA_TEST_INCLUDES "${audio_dir}" "${audio_dir}/include" "${audio_dir}/host_tests/fake"
     "${AKA_COMPONENT_DIR}/../aka_cs43131/include")
list(APPEND AKA_TEST_LIBS m)
