set(own_srcs
    aka_aac_decoder.c
    aka_adts.c
    aka_alac.c
    aka_faad.c
    aka_faad_mem.c
    aka_mp4.c
    aka_mp4_packets.c
    aka_stack_rtos.c)
set(alac_srcs
    alac/ag_dec.c
    alac/ALACBitUtilities.c
    alac/dp_dec.c)
file(GLOB faad_srcs RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
     "${CMAKE_CURRENT_SOURCE_DIR}/faad2/libfaad/*.c")

set(srcs "")
if(CONFIG_AKA_CODEC_AAC)
    set(srcs ${own_srcs} ${alac_srcs} ${faad_srcs})
endif()

idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS . faad2/include faad2/libfaad
    PRIV_REQUIRES aka_codec)

if(CONFIG_AKA_CODEC_AAC)
    # Sample loops; the default debug build is too slow for them.
    target_compile_options(${COMPONENT_LIB} PRIVATE -O2)

    # The third-party sources are kept as released (VENDORED.md lists the few
    # edits), so their warnings are not ours to fix.
    set_source_files_properties(${alac_srcs} ${faad_srcs} PROPERTIES COMPILE_OPTIONS -w)

    set(faad_config
        HAVE_INTTYPES_H=1 HAVE_MEMCPY=1 HAVE_STRING_H=1 HAVE_STRINGS_H=1
        HAVE_SYS_STAT_H=1 HAVE_SYS_TYPES_H=1 HAVE_LRINTF=1 STDC_HEADERS=1
        PACKAGE_VERSION="2.11.4")
    set_source_files_properties(${faad_srcs} PROPERTIES COMPILE_DEFINITIONS "${faad_config}")
    # FAAD2's malloc and free are replaced by aka_faad_mem.c.
    set_property(SOURCE faad2/libfaad/common.c APPEND PROPERTY COMPILE_DEFINITIONS
                 faad_malloc=faad_malloc_unused faad_free=faad_free_unused)
endif()
