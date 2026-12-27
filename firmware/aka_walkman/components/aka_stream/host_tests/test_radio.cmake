# The radio's state machine over a fake stream, player and network.
set(components "${AKA_COMPONENT_DIR}/..")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_radio_core.c"
    "${AKA_COMPONENT_DIR}/aka_radio_stations.c"
    "${AKA_COMPONENT_DIR}/aka_stream_url.c")
list(APPEND AKA_TEST_INCLUDES "${components}/aka_codec/host_tests/stubs"
    "${components}/aka_codec/include"
    "${components}/aka_player/include"
    "${components}/aka_core/include")
