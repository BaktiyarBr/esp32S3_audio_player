# The pipeline's pure parts: frames, Ogg pages, format choice and the buffer.
set(components "${AKA_COMPONENT_DIR}/..")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_stream_frames.c"
    "${AKA_COMPONENT_DIR}/aka_stream_ogg.c"
    "${AKA_COMPONENT_DIR}/aka_stream_filter.c"
    "${AKA_COMPONENT_DIR}/aka_stream_buffer.c")
list(APPEND AKA_TEST_INCLUDES "${components}/aka_codec/host_tests/stubs"
    "${components}/aka_codec/include")
