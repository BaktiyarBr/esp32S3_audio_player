# aka_codec as its own tests build it, plus this decoder and libwavpack.
set(wavpack_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${wavpack_dir}/../aka_codec")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
set(AKA_COMPONENT_DIR "${wavpack_dir}")

list(APPEND AKA_TEST_INCLUDES "${wavpack_dir}/../aka_codec/include" "${wavpack_dir}/../aka_codec")
list(APPEND AKA_TEST_SOURCES "${wavpack_dir}/aka_wv.c")
foreach(source common_utils decorr_utils entropy_utils open_utils read_words unpack
        unpack_floats unpack_seek unpack_utils)
    list(APPEND AKA_TEST_SOURCES "${wavpack_dir}/libwavpack/${source}.c")
    set_source_files_properties("${wavpack_dir}/libwavpack/${source}.c" PROPERTIES
        COMPILE_DEFINITIONS "NO_TAGS"
        COMPILE_OPTIONS "-Wno-sign-compare;-Wno-unused-parameter;-Wno-unused-variable;-Wno-old-style-declaration")
endforeach()
