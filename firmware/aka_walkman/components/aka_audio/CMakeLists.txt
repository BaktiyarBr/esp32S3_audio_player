idf_component_register(SRCS
        aka_audio_console.c
        aka_audio_control.c
        aka_audio_crc.c
        aka_audio_feed.c
        aka_audio_hooks.c
        aka_audio_i2s.c
        aka_audio_monitor.c
        aka_audio_port_i2s.c
        aka_audio_port_idf.c
        aka_audio_ring.c
        aka_audio_tone.c
    INCLUDE_DIRS include
    REQUIRES aka_core
    PRIV_REQUIRES aka_console aka_cs43131 esp_driver_i2s esp_event esp_pm esp_timer)
