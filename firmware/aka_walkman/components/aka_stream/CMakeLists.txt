set(srcs "")
if(CONFIG_AKA_STREAM)
    set(srcs aka_radio_console.c aka_radio_core.c aka_radio_rtos.c aka_radio_stations.c
             aka_stream_buffer.c aka_stream_client.c aka_stream_core.c aka_stream_filter.c
             aka_stream_frames.c aka_stream_http.c aka_stream_icy.c aka_stream_net.c
             aka_stream_ogg.c aka_stream_playlist.c aka_stream_rtos.c aka_stream_source.c
             aka_stream_url.c)
endif()

idf_component_register(SRCS ${srcs}
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS .
    REQUIRES aka_codec esp_common
    PRIV_REQUIRES aka_console aka_core aka_dsp aka_mode aka_player aka_ui aka_wifi esp-tls
                  esp_event
                  esp_hw_support esp_timer lwip mbedtls)
