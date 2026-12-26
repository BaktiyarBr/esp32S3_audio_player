# The player with the real AAC decoder, for an M4A with an edit list.
include("${CMAKE_CURRENT_LIST_DIR}/support/sources.cmake")
set(player_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${player_dir}/../aka_codec_aac")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
# A test has its own component on the include path; the decoder needs its own.
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${player_dir}")
