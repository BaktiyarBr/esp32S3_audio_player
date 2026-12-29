# The screen on the UI framework of aka_ui's host tests, with the real lyrics
# service and the fakes of aka_lyrics.
set(AKA_SCREEN_DIR "${AKA_COMPONENT_DIR}")
set(AKA_SCREEN_TESTS_DIR "${tests_dir}")
set(AKA_COMPONENT_DIR "${PROJECT_ROOT}/components/aka_ui")
set(tests_dir "${AKA_COMPONENT_DIR}/host_tests")
include("${tests_dir}/fake/sources.cmake")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}" "${AKA_COMPONENT_DIR}/include"
    "${PROJECT_ROOT}/components/aka_input/include")
set(tests_dir "${AKA_SCREEN_TESTS_DIR}")
set(AKA_COMPONENT_DIR "${AKA_SCREEN_DIR}")
include("${PROJECT_ROOT}/components/aka_lyrics/host_tests/support/sources.cmake")
list(APPEND AKA_TEST_SOURCES "${AKA_SCREEN_DIR}/aka_screen_lyrics.c")
include("${PROJECT_ROOT}/components/screens/aka_screen_library/host_tests/support/look_spy.cmake")
