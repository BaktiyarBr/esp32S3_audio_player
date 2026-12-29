# What every aka_codec_aac test links: the decoder, aka_codec around it, the
# third-party code as a library of its own, and the stubs.
set(codec_dir "${AKA_COMPONENT_DIR}/../aka_codec")
list(PREPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/stubs"
     "${codec_dir}/host_tests/stubs")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/support" "${codec_dir}/include"
     "${codec_dir}" "${AKA_COMPONENT_DIR}/faad2/include")
foreach(source aka_codec aka_codec_registry aka_decode_run aka_src aka_src_file)
    list(APPEND AKA_TEST_SOURCES "${codec_dir}/${source}.c")
endforeach()
foreach(source aka_aac_decoder aka_adts aka_alac aka_faad aka_faad_mem aka_mp4 aka_mp4_packets)
    list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/${source}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/host_tests/support/aka_stack_host.c")

if(NOT TARGET aka_aac_vendor)
    file(GLOB faad_sources "${AKA_COMPONENT_DIR}/faad2/libfaad/*.c")
    add_library(aka_aac_vendor STATIC ${faad_sources}
        "${AKA_COMPONENT_DIR}/alac/ag_dec.c"
        "${AKA_COMPONENT_DIR}/alac/ALACBitUtilities.c"
        "${AKA_COMPONENT_DIR}/alac/dp_dec.c")
    target_include_directories(aka_aac_vendor PRIVATE
        "${AKA_COMPONENT_DIR}/faad2/include" "${AKA_COMPONENT_DIR}/faad2/libfaad")
    target_compile_options(aka_aac_vendor PRIVATE -w -O2)
    target_compile_definitions(aka_aac_vendor PRIVATE
        HAVE_INTTYPES_H=1 HAVE_MEMCPY=1 HAVE_STRING_H=1 HAVE_STRINGS_H=1
        HAVE_SYS_STAT_H=1 HAVE_SYS_TYPES_H=1 HAVE_LRINTF=1 STDC_HEADERS=1
        PACKAGE_VERSION="2.11.4")
    set_property(SOURCE "${AKA_COMPONENT_DIR}/faad2/libfaad/common.c" APPEND PROPERTY
                 COMPILE_DEFINITIONS faad_malloc=faad_malloc_unused faad_free=faad_free_unused)
endif()
list(APPEND AKA_TEST_LIBS aka_aac_vendor m)
