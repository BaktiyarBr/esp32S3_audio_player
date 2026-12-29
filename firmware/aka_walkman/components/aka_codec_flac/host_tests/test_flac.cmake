# aka_codec's sources, stubs and helpers, plus this component's.
set(flac_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${flac_dir}/../aka_codec")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
set(AKA_COMPONENT_DIR "${flac_dir}")
list(PREPEND AKA_TEST_INCLUDES "${flac_dir}/host_tests/stubs" "${flac_dir}/vendor")
list(APPEND AKA_TEST_INCLUDES "${flac_dir}/../aka_codec" "${flac_dir}/../aka_codec/include"
     "${flac_dir}/host_tests/test_flac")
foreach(source aka_flac_core aka_flac_decoder aka_flac_frames)
    list(APPEND AKA_TEST_SOURCES "${flac_dir}/${source}.c")
endforeach()
