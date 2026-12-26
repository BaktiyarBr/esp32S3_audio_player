idf_component_register(SRCS
        aka_dsp.c
        aka_dsp_console.c
        aka_dsp_eq.c
        aka_dsp_hooks.c
        aka_dsp_lookup.c
        aka_dsp_port_idf.c
        aka_dsp_rg.c
        aka_dsp_volume.c
    INCLUDE_DIRS include
    PRIV_REQUIRES aka_audio aka_console aka_core aka_cs43131 aka_player aka_tags esp_timer)

# Sample loops; the default debug build is too slow for hi-res.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)

# aka_dsp_port_idf.c sees every stream the engine opens, for its sample rate, and
# every start of the DAC, to put the volume back.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=aka_audio_open"
                      "-Wl,--wrap=aka_cs43131_init")
