idf_component_register(SRCS
        aka_player_ahead.c
        aka_player_api.c
        aka_player_console.c
        aka_player_engine.c
        aka_player_report.c
        aka_player_rtos.c
        aka_player_stream.c
        aka_player_track.c
        aka_player_trim.c
        aka_playlist.c
        aka_queue.c
        aka_session.c
    INCLUDE_DIRS include
    REQUIRES aka_codec aka_core
    PRIV_REQUIRES aka_audio aka_console aka_dsd esp_event esp_hw_support esp_timer)

# Sample loops; the default debug build is too slow for hi-res.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
