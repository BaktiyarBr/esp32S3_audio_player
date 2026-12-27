# What the tests that decode link: the FLAC frame decoder of aka_codec_flac, the
# libopus of aka_codec_vorbis as a library of its own, and their stubs.
set(codec_dir "${AKA_COMPONENT_DIR}/../aka_codec")
set(flac_dir "${AKA_COMPONENT_DIR}/../aka_codec_flac")
set(vorbis_dir "${AKA_COMPONENT_DIR}/../aka_codec_vorbis")
list(PREPEND AKA_TEST_INCLUDES "${vorbis_dir}/host_tests/stubs" "${codec_dir}/host_tests/stubs")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/support" "${codec_dir}"
     "${codec_dir}/include" "${flac_dir}" "${flac_dir}/include" "${flac_dir}/vendor"
     "${vorbis_dir}/opus/include" "${AKA_COMPONENT_DIR}/../aka_player/include")
list(APPEND AKA_TEST_SOURCES "${codec_dir}/aka_src.c" "${flac_dir}/aka_flac_core.c"
     "${flac_dir}/aka_flac_frames.c" "${vorbis_dir}/host_tests/support/heap.c")
foreach(source clock decode json play proto resample session volume)
    list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_snap_${source}.c")
endforeach()

if(NOT TARGET aka_snap_opus)
    file(GLOB opus_sources "${vorbis_dir}/opus/celt/*.c" "${vorbis_dir}/opus/silk/*.c"
         "${vorbis_dir}/opus/src/*.c")
    add_library(aka_snap_opus STATIC ${opus_sources})
    target_include_directories(aka_snap_opus PRIVATE "${vorbis_dir}/opus/include"
        "${vorbis_dir}/opus/celt" "${vorbis_dir}/opus/silk")
    target_compile_options(aka_snap_opus PRIVATE -w -O2)
    target_compile_definitions(aka_snap_opus PRIVATE OPUS_BUILD FIXED_POINT DISABLE_FLOAT_API
        VAR_ARRAYS HAVE_LRINT HAVE_LRINTF HAVE_ALLOCA_H)
endif()
list(APPEND AKA_TEST_LIBS aka_snap_opus m)
