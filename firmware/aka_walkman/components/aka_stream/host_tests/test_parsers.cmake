# The parsers: addresses, replies, ICY metadata, playlists, the station list.
set(components "${AKA_COMPONENT_DIR}/..")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_stream_url.c"
    "${AKA_COMPONENT_DIR}/aka_stream_http.c"
    "${AKA_COMPONENT_DIR}/aka_stream_icy.c"
    "${AKA_COMPONENT_DIR}/aka_stream_playlist.c"
    "${AKA_COMPONENT_DIR}/aka_radio_stations.c")
list(APPEND AKA_TEST_INCLUDES "${components}/aka_codec/host_tests/stubs"
    "${components}/aka_codec/include")
