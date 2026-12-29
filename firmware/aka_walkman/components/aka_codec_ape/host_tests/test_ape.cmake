# aka_codec as its own tests build it, plus this decoder. host_tests/stubs adds
# the PSRAM capability to aka_codec's esp_heap_caps.h.
set(ape_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${ape_dir}/../aka_codec")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
set(AKA_COMPONENT_DIR "${ape_dir}")

list(PREPEND AKA_TEST_INCLUDES "${ape_dir}/host_tests/stubs")
list(APPEND AKA_TEST_INCLUDES "${ape_dir}/../aka_codec/include" "${ape_dir}/../aka_codec")
list(APPEND AKA_TEST_SOURCES "${ape_dir}/aka_ape.c" "${ape_dir}/aka_ape_header.c")
foreach(source decoder entropy predictor filter_1280_15 filter_16_11 filter_256_13 filter_32_10
        filter_64_11)
    list(APPEND AKA_TEST_SOURCES "${ape_dir}/demac/${source}.c")
    set_source_files_properties("${ape_dir}/demac/${source}.c" PROPERTIES
        COMPILE_OPTIONS "-Wno-sign-compare;-Wno-unused-parameter")
endforeach()
