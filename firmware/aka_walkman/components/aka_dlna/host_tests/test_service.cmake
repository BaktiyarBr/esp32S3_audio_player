# The renderer over real sockets on loopback: control points, subscribers and
# peers that misbehave (ticket 040, FR-1 to FR-4).
set(components "${AKA_COMPONENT_DIR}/..")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_dlna_xml.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_http.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_ssdp.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_desc.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_gena.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_volume.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_av.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_didl.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_server.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_service.c")
list(APPEND AKA_TEST_INCLUDES "${components}/aka_codec/host_tests/stubs")
