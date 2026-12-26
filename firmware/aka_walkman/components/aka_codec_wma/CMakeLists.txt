set(srcs)
if(CONFIG_AKA_CODEC_WMA)
    set(vendored
        rockbox/fft-ffmpeg.c
        rockbox/ffmpeg_bitstream.c
        rockbox/mdct.c
        rockbox/mdct_lookup.c
        rockbox/wmadeci.c
        rockbox/wmafixed.c)
    list(APPEND srcs aka_asf.c aka_wma.c ${vendored})
endif()

idf_component_register(SRCS ${srcs}
    PRIV_REQUIRES aka_codec)

if(CONFIG_AKA_CODEC_WMA)
    # The transform and the sample loops; the default debug build is too slow.
    target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
    # Third-party code: only the warnings its style trips are off.
    set_source_files_properties(${vendored} PROPERTIES COMPILE_OPTIONS
        "-Wno-sign-compare;-Wno-unused-parameter;-Wno-unused-variable;-Wno-unused-but-set-variable;-Wno-unused-function;-Wno-unused-value;-Wno-unused-const-variable;-Wno-missing-field-initializers;-Wno-implicit-fallthrough;-Wno-type-limits;-Wno-old-style-declaration")
endif()
