# The portable parts of the component, with the headers of its neighbours.
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_dsp_eq.c"
    "${AKA_COMPONENT_DIR}/aka_dsp_rg.c"
    "${AKA_COMPONENT_DIR}/aka_dsp_volume.c")
foreach(neighbour aka_audio aka_codec aka_cs43131 aka_player aka_tags)
    list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../${neighbour}/include")
endforeach()
list(APPEND AKA_TEST_LIBS m)
