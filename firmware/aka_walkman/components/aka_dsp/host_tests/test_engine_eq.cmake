# aka_dsp behind the real engine, on the engine's fake port.
include("${CMAKE_CURRENT_LIST_DIR}/control.cmake")
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/host_tests/fake/fake_hooks.c")
set(dsp_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${dsp_dir}/../aka_audio")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}")
include("${AKA_COMPONENT_DIR}/host_tests/fake/common.cmake")
set(AKA_COMPONENT_DIR "${dsp_dir}")
# As in the firmware: every stream the engine opens is seen.
list(APPEND AKA_TEST_LIBS "-Wl,--wrap=aka_audio_open")
