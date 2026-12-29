set(srcs "")
if(CONFIG_AKA_NET_SNAPCAST)
    set(srcs aka_snap_clock.c aka_snap_decode.c aka_snap_find.c aka_snap_json.c aka_snap_mode.c
             aka_snap_net.c aka_snap_play.c aka_snap_proto.c aka_snap_resample.c
             aka_snap_session.c aka_snap_volume.c)
endif()

idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS .
    PRIV_REQUIRES aka_audio aka_codec aka_codec_flac aka_codec_vorbis aka_core aka_dsp aka_mode
                  aka_player aka_settings aka_ui aka_wifi esp_app_format esp_event esp_hw_support
                  esp_timer esp_wifi lwip mdns)

if(CONFIG_AKA_NET_SNAPCAST)
    # Sample loops and checksums; the default debug build is too slow for them.
    target_compile_options(${COMPONENT_LIB} PRIVATE -O2)

    # libopus is built by aka_codec_vorbis, which keeps its headers to itself.
    # Without that decoder there is no Opus here either.
    if(CONFIG_AKA_CODEC_VORBIS)
        target_include_directories(${COMPONENT_LIB} PRIVATE
                                   "${COMPONENT_DIR}/../aka_codec_vorbis/opus/include")
    else()
        target_compile_definitions(${COMPONENT_LIB} PRIVATE AKA_SNAP_NO_OPUS)
    endif()
endif()
