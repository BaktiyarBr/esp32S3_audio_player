include("${tests_dir}/fake/sources.cmake")
# The console command, on a fake console in the test.
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_settings_console.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../aka_console/include")
