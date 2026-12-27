# What every aka_player test links: the player without its board parts, the real
# decoders' core with WAV, and a fake audio engine and port.
set(player_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${player_dir}/../aka_codec")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
set(AKA_COMPONENT_DIR "${player_dir}")
foreach(name ahead api engine report stream track trim)
    list(APPEND AKA_TEST_SOURCES "${player_dir}/aka_player_${name}.c")
endforeach()
# DSD: the real parser, decoder and DoP output, on the fake engine and DAC.
foreach(name decoder output parse stream)
    list(APPEND AKA_TEST_SOURCES "${player_dir}/../aka_dsd/aka_dsd_${name}.c")
endforeach()
# The MP3 decoder's heap stub has the PSRAM flag; it goes before aka_codec's.
list(PREPEND AKA_TEST_INCLUDES "${player_dir}/../aka_codec_mp3/host_tests/stubs"
     "${player_dir}/../aka_codec/host_tests/stubs")
list(APPEND AKA_TEST_INCLUDES "${player_dir}/../aka_dsd" "${player_dir}/../aka_dsd/include"
     "${player_dir}/../aka_cs43131/include")
list(APPEND AKA_TEST_SOURCES
    "${player_dir}/aka_playlist.c"
    "${player_dir}/aka_queue.c"
    "${player_dir}/aka_session.c"
    "${player_dir}/host_tests/support/fake_player.c")
list(APPEND AKA_TEST_INCLUDES
    "${player_dir}/host_tests/support"
    "${player_dir}/../aka_codec/include"
    "${player_dir}/../aka_audio/include")
