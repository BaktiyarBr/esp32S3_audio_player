list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_pm_dac.c"
                             "${AKA_COMPONENT_DIR}/../aka_dsp/aka_dsp_volume.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../aka_cs43131/include"
                              "${AKA_COMPONENT_DIR}/../aka_dsp/include")
list(APPEND AKA_TEST_LIBS m)
