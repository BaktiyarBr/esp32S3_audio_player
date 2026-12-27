# The DAC's standby over an idle power-down, with a fake chip, aka_pm and
# headphones task in the test itself.
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_hp_standby.c")
foreach(neighbour aka_core aka_cs43131)
    list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../${neighbour}/include")
endforeach()
list(APPEND AKA_TEST_LIBS "-Wl,--wrap=aka_cs43131_port_set_reset")
