# Every test of this component: the driver on the fake DAC.
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_cs43131.c"
    "${AKA_COMPONENT_DIR}/aka_cs43131_control.c"
    "${AKA_COMPONENT_DIR}/aka_cs43131_format.c"
    "${AKA_COMPONENT_DIR}/aka_cs43131_hp.c"
    "${AKA_COMPONENT_DIR}/aka_cs43131_regs.c"
    "${AKA_COMPONENT_DIR}/host_tests/fake/fake_dac.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/fake")
list(APPEND AKA_TEST_LIBS m)
