include("${tests_dir}/fake/sources.cmake")
# What the private header includes.
list(APPEND AKA_TEST_INCLUDES
    "${PROJECT_ROOT}/components/aka_lcd/include"
    "${PROJECT_ROOT}/components/screens/aka_screen_extra/include")
