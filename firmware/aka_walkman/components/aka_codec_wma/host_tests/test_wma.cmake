# aka_codec as its own tests build it, plus this decoder. host_tests/stubs adds
# the PSRAM capability to aka_codec's esp_heap_caps.h.
set(wma_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${wma_dir}/../aka_codec")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
set(AKA_COMPONENT_DIR "${wma_dir}")

list(PREPEND AKA_TEST_INCLUDES "${wma_dir}/host_tests/stubs")
list(APPEND AKA_TEST_INCLUDES "${wma_dir}/../aka_codec/include" "${wma_dir}/../aka_codec")
list(APPEND AKA_TEST_SOURCES "${wma_dir}/aka_wma.c" "${wma_dir}/aka_asf.c")
foreach(source fft-ffmpeg ffmpeg_bitstream mdct mdct_lookup wmadeci wmafixed)
    list(APPEND AKA_TEST_SOURCES "${wma_dir}/rockbox/${source}.c")
    set_source_files_properties("${wma_dir}/rockbox/${source}.c" PROPERTIES
        COMPILE_OPTIONS "-Wno-sign-compare;-Wno-unused-parameter;-Wno-unused-variable;-Wno-unused-but-set-variable;-Wno-unused-function;-Wno-unused-value;-Wno-missing-field-initializers;-Wno-implicit-fallthrough;-Wno-type-limits;-Wno-old-style-declaration;-Wno-shift-negative-value;-Wno-pointer-sign")
endforeach()
