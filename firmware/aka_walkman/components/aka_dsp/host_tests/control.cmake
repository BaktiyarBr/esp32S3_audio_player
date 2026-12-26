# The settings, both hooks and the tag lookup, on fakes of the DAC, the engine's
# hook, the tags and the port.
include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_dsp.c"
    "${AKA_COMPONENT_DIR}/aka_dsp_hooks.c"
    "${AKA_COMPONENT_DIR}/aka_dsp_lookup.c"
    "${AKA_COMPONENT_DIR}/host_tests/fake/fake_system.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/fake")
