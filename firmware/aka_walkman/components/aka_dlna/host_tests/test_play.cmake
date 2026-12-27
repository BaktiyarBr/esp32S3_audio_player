# What the player task does, with a fake player, stream and server (ticket 040,
# FR-2, FR-3, FR-5 and the edge cases), and the ranged and L16 sources.
set(components "${AKA_COMPONENT_DIR}/..")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_dlna_xml.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_http.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_didl.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_source.c"
    "${components}/aka_codec/aka_src.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_play.c")
list(APPEND AKA_TEST_INCLUDES
    "${components}/aka_codec/host_tests/stubs"
    "${components}/aka_codec/include"
    "${components}/aka_player/include"
    "${components}/aka_stream/include")
