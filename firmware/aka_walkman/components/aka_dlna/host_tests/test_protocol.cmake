# The text the renderer reads and writes: XML, HTTP requests, SSDP, the
# descriptions, subscriptions, metadata and the volume rules.
set(components "${AKA_COMPONENT_DIR}/..")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_dlna_xml.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_http.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_ssdp.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_desc.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_gena.c"
    "${AKA_COMPONENT_DIR}/aka_dlna_volume.c")
list(APPEND AKA_TEST_INCLUDES "${components}/aka_codec/host_tests/stubs")
