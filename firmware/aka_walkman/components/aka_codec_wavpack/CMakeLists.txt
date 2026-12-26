set(srcs)
if(CONFIG_AKA_CODEC_WAVPACK)
    set(vendored
        libwavpack/common_utils.c
        libwavpack/decorr_utils.c
        libwavpack/entropy_utils.c
        libwavpack/open_utils.c
        libwavpack/read_words.c
        libwavpack/unpack.c
        libwavpack/unpack_floats.c
        libwavpack/unpack_seek.c
        libwavpack/unpack_utils.c)
    list(APPEND srcs aka_wv.c ${vendored})
endif()

idf_component_register(SRCS ${srcs}
    PRIV_REQUIRES aka_codec)

if(CONFIG_AKA_CODEC_WAVPACK)
    # Sample loops; the default debug build is too slow for hi-res.
    target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
    # No tags (another part of the player reads them), no DSD, no old formats.
    set_source_files_properties(${vendored} PROPERTIES
        COMPILE_DEFINITIONS "NO_TAGS"
        COMPILE_OPTIONS "-Wno-sign-compare;-Wno-unused-parameter;-Wno-unused-variable;-Wno-old-style-declaration")
endif()
