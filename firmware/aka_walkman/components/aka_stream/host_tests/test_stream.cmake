# The stream as a whole on a fake network and clock: connect, redirect, drop,
# reconnect, underrun and resume.
set(components "${AKA_COMPONENT_DIR}/..")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_stream_url.c"
    "${AKA_COMPONENT_DIR}/aka_stream_http.c"
    "${AKA_COMPONENT_DIR}/aka_stream_icy.c"
    "${AKA_COMPONENT_DIR}/aka_stream_playlist.c"
    "${AKA_COMPONENT_DIR}/aka_stream_client.c"
    "${AKA_COMPONENT_DIR}/aka_stream_frames.c"
    "${AKA_COMPONENT_DIR}/aka_stream_ogg.c"
    "${AKA_COMPONENT_DIR}/aka_stream_filter.c"
    "${AKA_COMPONENT_DIR}/aka_stream_buffer.c"
    "${AKA_COMPONENT_DIR}/aka_stream_core.c"
    "${AKA_COMPONENT_DIR}/aka_stream_source.c")
list(APPEND AKA_TEST_INCLUDES "${components}/aka_codec/host_tests/stubs"
    "${components}/aka_codec/include")
