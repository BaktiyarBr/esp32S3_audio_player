idf_component_register(SRCS
        aka_aiff.c
        aka_codec.c
        aka_codec_console.c
        aka_codec_registry.c
        aka_decode_run.c
        aka_pcm_chunks.c
        aka_pcm_convert.c
        aka_pcm_stream.c
        aka_src.c
        aka_src_file.c
        aka_wav.c
    INCLUDE_DIRS include
    PRIV_REQUIRES aka_console aka_core esp_rom esp_timer pthread)

# Sample loops; the default debug build is too slow for hi-res.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
