# The same with the real player in front, as its own tests build it.
include("${CMAKE_CURRENT_LIST_DIR}/control.cmake")
set(dsp_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${dsp_dir}/../aka_player")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
set(AKA_COMPONENT_DIR "${dsp_dir}")
list(APPEND AKA_TEST_INCLUDES "${dsp_dir}/../aka_player")
# As in the firmware: every stream the engine opens is seen.
list(APPEND AKA_TEST_LIBS "-Wl,--wrap=aka_audio_open")
