# What every aka_player test links: the player without its board parts, the real
# decoders' core with WAV, and a fake audio engine and port.
set(player_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${player_dir}/../aka_codec")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
set(AKA_COMPONENT_DIR "${player_dir}")
foreach(name ahead api engine report stream track trim)
    list(APPEND AKA_TEST_SOURCES "${player_dir}/aka_player_${name}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES
    "${player_dir}/aka_playlist.c"
    "${player_dir}/aka_queue.c"
    "${player_dir}/aka_session.c"
    "${player_dir}/host_tests/support/fake_player.c")
list(APPEND AKA_TEST_INCLUDES
    "${player_dir}/host_tests/support"
    "${player_dir}/../aka_codec/include"
    "${player_dir}/../aka_audio/include")
