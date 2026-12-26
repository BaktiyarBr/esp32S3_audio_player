idf_component_register(SRCS
        aka_codec_mp3.c
        aka_mp3_frame.c
        aka_mp3_stream.c
        minimp3_impl.c
    PRIV_INCLUDE_DIRS . minimp3
    PRIV_REQUIRES aka_codec aka_core)

# The synthesis filter; the default debug build is too slow for it.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
