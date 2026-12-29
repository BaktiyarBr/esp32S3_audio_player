set(srcs "")
if(CONFIG_AKA_CLOCK)
    set(srcs aka_screen_alarm.c aka_screen_alarm_idf.c aka_screen_sleep.c)
endif()

idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS .
    PRIV_REQUIRES aka_clock aka_core aka_lcd aka_settings aka_stream aka_ui)
