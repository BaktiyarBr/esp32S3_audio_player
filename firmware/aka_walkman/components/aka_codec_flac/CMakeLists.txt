idf_component_register(SRCS
        aka_flac_core.c
        aka_flac_decoder.c
        aka_flac_frames.c
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS vendor
    REQUIRES aka_codec)

# Bit unpacking and prediction; the default debug build is too slow for hi-res.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
