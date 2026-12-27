include("${CMAKE_CURRENT_LIST_DIR}/support/sources.cmake")
set(dsd_support "${AKA_COMPONENT_DIR}/../aka_dsd/host_tests/support")
list(APPEND AKA_TEST_SOURCES "${dsd_support}/dsd_files.c")
list(APPEND AKA_TEST_INCLUDES "${dsd_support}")
