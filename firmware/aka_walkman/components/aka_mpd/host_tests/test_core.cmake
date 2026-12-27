# The mode's state machine over a fake server, stream and player.
set(components "${AKA_COMPONENT_DIR}/..")
foreach(source audio conn core flac list proto)
    list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_mpd_${source}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${components}/aka_codec/aka_src.c")
list(APPEND AKA_TEST_INCLUDES "${components}/aka_codec/host_tests/stubs"
    "${components}/aka_codec/include"
    "${components}/aka_player/include"
    "${components}/aka_stream/include")
