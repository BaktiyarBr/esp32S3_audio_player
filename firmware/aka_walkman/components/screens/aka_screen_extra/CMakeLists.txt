idf_component_register(SRCS
        aka_extra_bands.c
        aka_extra_battery.c
        aka_extra_console.c
        aka_extra_keys.c
        aka_extra_meter.c
        aka_extra_notices.c
        aka_extra_port.c
        aka_extra_progress.c
        aka_extra_sources.c
        aka_extra_splash.c
        aka_extra_state.c
        aka_extra_visualizer.c
        aka_tape.c
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS .
    REQUIRES esp_common
    PRIV_REQUIRES aka_audio aka_console aka_core aka_lcd aka_mode aka_player aka_power aka_sd aka_ui
        esp_app_format esp_event esp_timer)
