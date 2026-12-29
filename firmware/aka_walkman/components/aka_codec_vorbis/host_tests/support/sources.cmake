# What every aka_codec_vorbis test links: the decoder, aka_codec and the FLAC
# frame decoder around it, the third-party code as a library of its own, and the
# stubs.
set(codec_dir "${AKA_COMPONENT_DIR}/../aka_codec")
set(flac_dir "${AKA_COMPONENT_DIR}/../aka_codec_flac")
set(mine "${AKA_COMPONENT_DIR}")
list(PREPEND AKA_TEST_INCLUDES "${mine}/host_tests/stubs" "${codec_dir}/host_tests/stubs")
list(APPEND AKA_TEST_INCLUDES "${mine}/host_tests/support" "${mine}/libogg/include"
     "${mine}/tremor" "${mine}/opus/include" "${codec_dir}" "${codec_dir}/include"
     "${flac_dir}" "${flac_dir}/include" "${flac_dir}/vendor")
foreach(source aka_codec aka_codec_registry aka_decode_run aka_src aka_src_file)
    list(APPEND AKA_TEST_SOURCES "${codec_dir}/${source}.c")
endforeach()
foreach(source aka_flac_core aka_flac_frames)
    list(APPEND AKA_TEST_SOURCES "${flac_dir}/${source}.c")
endforeach()
foreach(source arena codec decoder ebml flac mkv_head mkv_track ogg ogg_track opus replay vorbis)
    list(APPEND AKA_TEST_SOURCES "${mine}/aka_vbs_${source}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${mine}/host_tests/support/heap.c")

if(NOT TARGET aka_vbs_vendor)
    file(GLOB vendor_sources "${mine}/libogg/*.c" "${mine}/tremor/*.c" "${mine}/opus/celt/*.c"
         "${mine}/opus/silk/*.c" "${mine}/opus/src/*.c")
    add_library(aka_vbs_vendor STATIC ${vendor_sources})
    target_include_directories(aka_vbs_vendor PRIVATE "${mine}/libogg/include" "${mine}/tremor"
        "${mine}/opus/include" "${mine}/opus/celt" "${mine}/opus/silk")
    target_compile_options(aka_vbs_vendor PRIVATE -w -O2)
    target_compile_definitions(aka_vbs_vendor PRIVATE OPUS_BUILD FIXED_POINT DISABLE_FLOAT_API
        VAR_ARRAYS HAVE_LRINT HAVE_LRINTF HAVE_ALLOCA_H)
endif()
# The allocator that the library calls is one of the test's own sources.
list(APPEND AKA_TEST_LIBS -Wl,--start-group aka_vbs_vendor -Wl,--end-group m)
