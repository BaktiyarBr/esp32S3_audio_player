# The switching and the console command, on a fake port and console in the test.
list(APPEND AKA_TEST_SOURCES
     "${AKA_COMPONENT_DIR}/aka_mode_core.c"
     "${AKA_COMPONENT_DIR}/aka_mode_console.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../aka_console/include")
