idf_component_register(SRCS
        aka_dsd_console.c
        aka_dsd_decoder.c
        aka_dsd_output.c
        aka_dsd_parse.c
        aka_dsd_play.c
        aka_dsd_port_idf.c
        aka_dsd_stream.c
    INCLUDE_DIRS include
    REQUIRES aka_codec
    PRIV_REQUIRES aka_audio aka_console aka_core aka_cs43131 esp_rom)

# Sample loops; the default debug build is too slow for DSD128.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
