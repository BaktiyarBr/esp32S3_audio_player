# Host unit tests. Every components/<c>/host_tests/<test>.c (screens too) is one
# Unity executable and one ctest; nothing here needs editing to add a test.
#   <test>/*.c   optional extra sources next to the test file
#   <test>.cmake optional: append to AKA_TEST_SOURCES, AKA_TEST_INCLUDES or
#                AKA_TEST_LIBS (AKA_COMPONENT_DIR is the component's folder)
# Each test links aka_core's portable parts and the ESP-IDF stubs in stubs/.
cmake_minimum_required(VERSION 3.16)
project(aka_host_tests C)
enable_testing()

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_EXTENSIONS ON)

get_filename_component(PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(CORE_DIR "${PROJECT_ROOT}/components/aka_core")

if(DEFINED ENV{IDF_PATH})
    set(IDF_DIR "$ENV{IDF_PATH}")
else()
    set(IDF_DIR "$ENV{HOME}/lib/esp-idf")
endif()
set(UNITY_DIR "${IDF_DIR}/components/unity/unity")
if(NOT EXISTS "${UNITY_DIR}/src/unity.c")
    message(FATAL_ERROR "Unity not found in ${UNITY_DIR}. Load ESP-IDF first (export.sh).")
endif()

find_package(Threads REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_library(unity STATIC "${UNITY_DIR}/src/unity.c")
target_include_directories(unity PUBLIC "${UNITY_DIR}/src")

add_library(aka_core_host STATIC
    "${CORE_DIR}/aka_registry.c"
    "${CORE_DIR}/aka_shutdown.c"
    "${CORE_DIR}/aka_events.c"
    stubs/host_log.c
    stubs/shutdown_port_host.c)
target_include_directories(aka_core_host PUBLIC
    stubs
    "${CORE_DIR}"
    "${CORE_DIR}/include"
    "${PROJECT_ROOT}/main")
target_compile_options(aka_core_host PRIVATE -Wall -Wextra)
target_link_libraries(aka_core_host PUBLIC Threads::Threads)

file(GLOB test_files CONFIGURE_DEPENDS
     "${PROJECT_ROOT}/components/*/host_tests/*.c"
     "${PROJECT_ROOT}/components/screens/*/host_tests/*.c")

foreach(test_file ${test_files})
    get_filename_component(tests_dir "${test_file}" DIRECTORY)
    get_filename_component(stem "${test_file}" NAME_WE)
    get_filename_component(AKA_COMPONENT_DIR "${tests_dir}" DIRECTORY)
    get_filename_component(component "${AKA_COMPONENT_DIR}" NAME)

    file(GLOB AKA_TEST_SOURCES CONFIGURE_DEPENDS "${tests_dir}/${stem}/*.c")
    set(AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}" "${AKA_COMPONENT_DIR}/include")
    set(AKA_TEST_LIBS "")
    include("${tests_dir}/${stem}.cmake" OPTIONAL)

    set(target "${component}__${stem}")
    add_executable(${target} "${test_file}" ${AKA_TEST_SOURCES})
    target_include_directories(${target} PRIVATE ${AKA_TEST_INCLUDES})
    target_compile_options(${target} PRIVATE -Wall -Wextra)
    target_link_libraries(${target} PRIVATE aka_core_host unity ${AKA_TEST_LIBS})
    add_test(NAME "${component}.${stem}" COMMAND ${target})
    # Tests create files by relative names (player_a.wav, ./cut.aiff), so each
    # runs in its own folder: with ctest -j they would overwrite each other's.
    set(run_dir "${CMAKE_CURRENT_BINARY_DIR}/run/${target}")
    file(MAKE_DIRECTORY "${run_dir}")
    set_tests_properties("${component}.${stem}" PROPERTIES
                         TIMEOUT 30 WORKING_DIRECTORY "${run_dir}")
endforeach()

# Project tools: the licence check (on the repository too) and the format check.
add_test(NAME tools.check_licenses
         COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_licenses.py")
add_test(NAME tools.format_check
         COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_format_check.py")
set_tests_properties(tools.check_licenses tools.format_check PROPERTIES TIMEOUT 120)

# SD fixture pack tools (tools/make_fixtures.py and friends).
add_test(NAME fixtures.tools
         COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_fixtures.py")
set_tests_properties(fixtures.tools PROPERTIES TIMEOUT 600)

# Pin map checks: the real header must pass, the bad fixture must exit 1.
set(CHECK_PINS "${PROJECT_ROOT}/tools/check_pins.py")
add_test(NAME check_pins.board_pins
         COMMAND ${Python3_EXECUTABLE} "${CHECK_PINS}" "${PROJECT_ROOT}/main/board_pins.h")
foreach(fixture bad_pins alias_pins)
    add_test(NAME check_pins.${fixture}
             COMMAND sh -c "\"$1\" \"$2\" \"$3\"; test $? -eq 1" sh
             "${Python3_EXECUTABLE}" "${CHECK_PINS}"
             "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/${fixture}.h")
endforeach()
