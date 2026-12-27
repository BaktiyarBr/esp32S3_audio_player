# The profile formats, the choice of a profile and the files on the card.
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_hp_autoeq.c"
    "${AKA_COMPONENT_DIR}/aka_hp_json.c"
    "${AKA_COMPONENT_DIR}/aka_hp_measure.c"
    "${AKA_COMPONENT_DIR}/aka_hp_profile.c"
    "${AKA_COMPONENT_DIR}/aka_hp_store.c")
foreach(neighbour aka_cs43131 aka_dsp)
    list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../${neighbour}/include")
endforeach()
list(APPEND AKA_TEST_LIBS m)
