set(srcs)
if(CONFIG_AKA_CODEC_APE)
    set(vendored
        demac/decoder.c
        demac/entropy.c
        demac/filter_1280_15.c
        demac/filter_16_11.c
        demac/filter_256_13.c
        demac/filter_32_10.c
        demac/filter_64_11.c
        demac/predictor.c)
    list(APPEND srcs aka_ape.c aka_ape_header.c ${vendored})
endif()

idf_component_register(SRCS ${srcs}
    PRIV_REQUIRES aka_codec esp_rom)

if(CONFIG_AKA_CODEC_APE)
    # The filters run for every sample; the default debug build is far too slow.
    target_compile_options(${COMPONENT_LIB} PRIVATE -O3)
    # Third-party code: only the warnings its style trips are off.
    set_source_files_properties(${vendored} PROPERTIES COMPILE_OPTIONS
        "-Wno-sign-compare;-Wno-unused-parameter")
endif()
