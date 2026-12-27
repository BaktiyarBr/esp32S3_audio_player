list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_ble_dfu.c")

# tools/ble_dfu.py talks to this code: the tool's test runs against it.
add_executable(aka_ble_dfu_sim "${AKA_COMPONENT_DIR}/host_tests/sim/dfu_sim.c"
    "${AKA_COMPONENT_DIR}/aka_ble_dfu.c")
target_include_directories(aka_ble_dfu_sim PRIVATE "${AKA_COMPONENT_DIR}")
target_compile_options(aka_ble_dfu_sim PRIVATE -Wall -Wextra)
add_test(NAME aka_ble.tool
         COMMAND ${Python3_EXECUTABLE} "${AKA_COMPONENT_DIR}/host_tests/test_ble_dfu.py"
         $<TARGET_FILE:aka_ble_dfu_sim> "${PROJECT_ROOT}/tools/ble_dfu.py")
set_tests_properties(aka_ble.tool PROPERTIES TIMEOUT 120)
