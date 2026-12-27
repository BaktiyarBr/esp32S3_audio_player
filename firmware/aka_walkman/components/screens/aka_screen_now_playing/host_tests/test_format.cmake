list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_np_format.c"
    "${AKA_COMPONENT_DIR}/aka_np_sniff.c")
foreach(other aka_player aka_tags)
    list(APPEND AKA_TEST_INCLUDES "${PROJECT_ROOT}/components/${other}/include")
endforeach()
