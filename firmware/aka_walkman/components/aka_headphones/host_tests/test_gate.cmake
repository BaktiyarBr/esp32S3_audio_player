# The whole path to the DAC's registers: the real driver on its fake chip, the
# gate, the standby and the plug logic, wrapped as on the board.
set(dac "${AKA_COMPONENT_DIR}/../aka_cs43131")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_hp_gate.c"
    "${AKA_COMPONENT_DIR}/aka_hp_dsd.c"
    "${AKA_COMPONENT_DIR}/aka_hp_preamp.c"
    "${AKA_COMPONENT_DIR}/aka_hp_standby.c"
    "${AKA_COMPONENT_DIR}/aka_hp_logic.c"
    "${AKA_COMPONENT_DIR}/aka_hp_measure.c"
    "${dac}/aka_cs43131.c"
    "${dac}/aka_cs43131_control.c"
    "${dac}/aka_cs43131_format.c"
    "${dac}/aka_cs43131_hp.c"
    "${dac}/aka_cs43131_regs.c"
    "${dac}/host_tests/fake/fake_dac.c")
list(APPEND AKA_TEST_INCLUDES "${dac}" "${dac}/host_tests/fake" "${dac}/include")
foreach(neighbour aka_audio aka_dsp)
    list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../${neighbour}/include")
endforeach()
list(APPEND AKA_TEST_LIBS m
    "-Wl,--wrap=cs43131_write_list"
    "-Wl,--wrap=cs43131_write"
    "-Wl,--wrap=cs43131_read"
    "-Wl,--wrap=aka_cs43131_power_down"
    "-Wl,--wrap=aka_cs43131_port_write"
    "-Wl,--wrap=aka_cs43131_port_set_reset")
