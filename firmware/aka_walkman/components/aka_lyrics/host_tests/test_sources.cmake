# The tag fixture generator of aka_tags and what it is built on.
include("${CMAKE_CURRENT_LIST_DIR}/support/sources.cmake")
set(AKA_COMPONENT_DIR "${PROJECT_ROOT}/components/aka_codec")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
set(AKA_COMPONENT_DIR "${PROJECT_ROOT}/components/aka_lyrics")
list(APPEND AKA_TEST_SOURCES "${PROJECT_ROOT}/components/aka_tags/host_tests/support/tag_files.c")
list(APPEND AKA_TEST_INCLUDES "${PROJECT_ROOT}/components/aka_tags/host_tests/support")
list(PREPEND AKA_TEST_INCLUDES "${PROJECT_ROOT}/components/aka_tags/host_tests/stubs")
