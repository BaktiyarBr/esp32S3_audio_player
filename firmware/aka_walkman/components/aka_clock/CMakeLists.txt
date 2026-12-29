set(srcs "")
if(CONFIG_AKA_CLOCK)
    set(srcs aka_clock_console.c aka_clock_core.c aka_clock_list.c aka_clock_parse.c
             aka_clock_player.c aka_clock_ring.c aka_clock_rtos.c aka_clock_sleep.c
             aka_clock_time.c aka_clock_tone.c)
endif()

idf_component_register(SRCS ${srcs}
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS .
    REQUIRES aka_core esp_common
    PRIV_REQUIRES aka_audio aka_codec aka_console aka_cs43131 aka_dsp aka_mode aka_player
                  aka_pm aka_power aka_settings aka_stream aka_ui aka_wifi esp_event esp_pm
                  esp_timer)

# aka_clock_rtos.c: aka_pm keeps the display lit while an alarm rings.
if(CONFIG_AKA_CLOCK)
    target_link_libraries(${COMPONENT_LIB} INTERFACE
        "-Wl,--wrap=aka_pm_waiting_for_user")
endif()
