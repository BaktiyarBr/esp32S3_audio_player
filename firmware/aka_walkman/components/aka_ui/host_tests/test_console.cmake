include("${tests_dir}/fake/sources.cmake")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_ui_console.c"
    "${AKA_COMPONENT_DIR}/../aka_console/aka_console_exec.c"
    "${AKA_COMPONENT_DIR}/../aka_console/aka_console_split.c")
list(APPEND AKA_TEST_INCLUDES
    "${AKA_COMPONENT_DIR}/../aka_console"
    "${AKA_COMPONENT_DIR}/../aka_console/include"
    "${AKA_COMPONENT_DIR}/../aka_input/include")
