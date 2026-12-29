set(own_srcs
    aka_vbs_arena.c
    aka_vbs_codec.c
    aka_vbs_decoder.c
    aka_vbs_ebml.c
    aka_vbs_flac.c
    aka_vbs_mkv_head.c
    aka_vbs_mkv_track.c
    aka_vbs_ogg.c
    aka_vbs_ogg_track.c
    aka_vbs_opus.c
    aka_vbs_replay.c
    aka_vbs_vorbis.c)
file(GLOB vendor_srcs RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
     "${CMAKE_CURRENT_SOURCE_DIR}/libogg/*.c"
     "${CMAKE_CURRENT_SOURCE_DIR}/tremor/*.c"
     "${CMAKE_CURRENT_SOURCE_DIR}/opus/celt/*.c"
     "${CMAKE_CURRENT_SOURCE_DIR}/opus/silk/*.c"
     "${CMAKE_CURRENT_SOURCE_DIR}/opus/src/*.c")

set(srcs "")
if(CONFIG_AKA_CODEC_VORBIS)
    set(srcs ${own_srcs} ${vendor_srcs})
endif()

idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS . libogg/include tremor opus/include opus/celt opus/silk
    PRIV_REQUIRES aka_codec aka_codec_flac)

if(CONFIG_AKA_CODEC_VORBIS)
    # Sample loops; the default debug build is too slow for them.
    target_compile_options(${COMPONENT_LIB} PRIVATE -O2)

    # The third-party sources are kept as released (VENDORED.md lists the few
    # edits), so their warnings are not ours to fix.
    set_source_files_properties(${vendor_srcs} PROPERTIES COMPILE_OPTIONS -w)

    # libopus in fixed point, decoding only, with its arrays on the stack.
    set_source_files_properties(${vendor_srcs} aka_vbs_opus.c PROPERTIES COMPILE_DEFINITIONS
        "OPUS_BUILD=1;FIXED_POINT=1;DISABLE_FLOAT_API=1;VAR_ARRAYS=1;HAVE_LRINT=1;HAVE_LRINTF=1;HAVE_ALLOCA_H=1")
endif()
