# The state machine over a fake port.
foreach(source lyrion_core lyrion_report lyrion_proto lyrion_volume)
    list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/${source}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/../aka_dsp/aka_dsp_volume.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../aka_dsp/include"
     "${AKA_COMPONENT_DIR}/../aka_player/include" "${PROJECT_ROOT}/tests/host/fixtures")
list(APPEND AKA_TEST_LIBS m)
