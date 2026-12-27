include("${tests_dir}/support/sources.cmake")
list(APPEND AKA_TEST_SOURCES
    "${components_dir}/aka_console/aka_console_exec.c"
    "${components_dir}/aka_console/aka_console_split.c")
list(APPEND AKA_TEST_INCLUDES "${components_dir}/aka_console")
