set(srcs "")
if(CONFIG_AKA_MPD)
    set(srcs aka_mpd_audio.c aka_mpd_conn.c aka_mpd_console.c aka_mpd_core.c aka_mpd_flac.c
             aka_mpd_list.c aka_mpd_net.c aka_mpd_proto.c aka_mpd_rtos.c)
endif()

idf_component_register(SRCS ${srcs}
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS .
    REQUIRES esp_common
    PRIV_REQUIRES aka_codec aka_console aka_core aka_dsp aka_mode aka_player aka_settings
                  aka_stream aka_ui aka_wifi esp_driver_uart esp_event esp_timer lwip)
