# The screen with the UI framework of aka_ui's host tests and the fakes above.
set(AKA_NP_DIR "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${PROJECT_ROOT}/components/aka_ui")
set(AKA_NP_TESTS_DIR "${tests_dir}")
set(tests_dir "${AKA_COMPONENT_DIR}/host_tests")
include("${tests_dir}/fake/sources.cmake")
set(tests_dir "${AKA_NP_TESTS_DIR}")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}" "${AKA_COMPONENT_DIR}/include")
set(AKA_COMPONENT_DIR "${AKA_NP_DIR}")

set(AKA_EXTRA_DIR "${PROJECT_ROOT}/components/screens/aka_screen_extra")
list(APPEND AKA_TEST_SOURCES
    "${AKA_NP_DIR}/aka_np_cassette.c"
    "${AKA_NP_DIR}/aka_np_draw.c"
    "${AKA_NP_DIR}/aka_np_format.c"
    "${AKA_NP_DIR}/aka_np_loud.c"
    "${AKA_NP_DIR}/aka_np_marks.c"
    "${AKA_NP_DIR}/aka_np_media.c"
    "${AKA_NP_DIR}/aka_np_poster.c"
    "${AKA_NP_DIR}/aka_np_screen.c"
    "${AKA_NP_DIR}/aka_np_sniff.c"
    "${AKA_NP_DIR}/aka_np_text.c"
    "${AKA_NP_DIR}/aka_np_view.c"
    "${AKA_EXTRA_DIR}/aka_tape.c"
    "${tests_dir}/fake/fake_np.c")
foreach(other aka_player aka_tags aka_dsp aka_power aka_input)
    list(APPEND AKA_TEST_INCLUDES "${PROJECT_ROOT}/components/${other}/include")
endforeach()
list(APPEND AKA_TEST_INCLUDES "${tests_dir}/fake" "${AKA_EXTRA_DIR}/include")
set_property(SOURCE "${tests_dir}/test_screen.c" PROPERTY COMPILE_DEFINITIONS
    "AKA_GOLDEN_DIR=\"${PROJECT_ROOT}/tests/golden\"")
