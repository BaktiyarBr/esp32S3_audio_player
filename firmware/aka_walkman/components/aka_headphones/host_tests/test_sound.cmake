# A profile on the sound, with a fake equaliser and settings in the test itself.
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_hp_preamp.c"
    "${AKA_COMPONENT_DIR}/aka_hp_sound.c")
foreach(neighbour aka_audio aka_cs43131 aka_dsp aka_settings)
    list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../${neighbour}/include")
endforeach()
list(APPEND AKA_TEST_LIBS m)
