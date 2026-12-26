include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
set(CONSOLE_DIR "${AKA_COMPONENT_DIR}/../aka_console")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_cs43131_console.c"
    "${CONSOLE_DIR}/aka_console_exec.c"
    "${CONSOLE_DIR}/aka_console_split.c")
list(APPEND AKA_TEST_INCLUDES "${CONSOLE_DIR}" "${CONSOLE_DIR}/include" "${CONSOLE_DIR}/host_tests")
