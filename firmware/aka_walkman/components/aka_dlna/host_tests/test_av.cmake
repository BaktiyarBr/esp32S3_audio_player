# The renderer's actions, state and metadata (ticket 040, FR-2, FR-3, FR-4).
set(components "${AKA_COMPONENT_DIR}/..")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_dlna_xml.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_http.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_desc.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_volume.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_av.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_didl.c")
list(APPEND AKA_TEST_INCLUDES "${components}/aka_codec/host_tests/stubs")
