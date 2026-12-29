set(srcs "")
if(CONFIG_AKA_NET_LYRION)
    set(srcs lyrion_core.c lyrion_decode.c lyrion_mode.c lyrion_net.c lyrion_proto.c
             lyrion_query.c lyrion_report.c lyrion_ring.c lyrion_socket.c lyrion_source.c
             lyrion_task.c lyrion_text.c lyrion_volume.c)
endif()

idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS .
    REQUIRES esp_common
    PRIV_REQUIRES aka_audio aka_codec aka_core aka_dsd aka_dsp aka_mode aka_player aka_settings
                  aka_wifi esp_event esp_timer lwip mdns)
