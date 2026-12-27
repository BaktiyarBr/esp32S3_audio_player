# The plug logic and the gain rules, with a fake DAC in the test itself.
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_hp_logic.c"
    "${AKA_COMPONENT_DIR}/aka_hp_measure.c")
foreach(neighbour aka_cs43131 aka_dsp)
    list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../${neighbour}/include")
endforeach()
list(APPEND AKA_TEST_LIBS m)
