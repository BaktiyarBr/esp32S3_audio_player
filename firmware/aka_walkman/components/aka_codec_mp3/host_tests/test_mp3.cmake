# The MP3 sources on top of the whole aka_codec, which this test borrows along
# with its stubs and file helpers.
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/minimp3")
foreach(source aka_codec_mp3 aka_mp3_frame aka_mp3_stream minimp3_impl)
    list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/${source}.c")
endforeach()

set(mp3_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${mp3_dir}/../aka_codec")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}" "${AKA_COMPONENT_DIR}/include")
set(AKA_COMPONENT_DIR "${mp3_dir}")
# Last, so that these stubs come before the borrowed ones.
list(PREPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/stubs")
