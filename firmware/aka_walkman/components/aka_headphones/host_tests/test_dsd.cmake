# The DAC's DSD volume under a profile's preamp, with a fake register writer in
# the test itself.
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_hp_dsd.c"
    "${AKA_COMPONENT_DIR}/aka_hp_preamp.c")
foreach(neighbour aka_audio aka_cs43131 aka_dsp)
    list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../${neighbour}/include")
endforeach()
list(APPEND AKA_TEST_LIBS m)
