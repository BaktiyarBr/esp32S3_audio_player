# The portable parts that need no fake: protocol, volume policy, parsers, ring.
foreach(source lyrion_proto lyrion_ring lyrion_text lyrion_volume)
    list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/${source}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/../aka_dsp/aka_dsp_volume.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../aka_dsp/include"
     "${PROJECT_ROOT}/tests/host/fixtures")
list(APPEND AKA_TEST_LIBS m)
