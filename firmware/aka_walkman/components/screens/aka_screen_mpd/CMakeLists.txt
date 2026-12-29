set(srcs "")
if(CONFIG_AKA_MPD)
    set(srcs aka_screen_mpd.c aka_screen_mpd_idf.c)
endif()

idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS .
    PRIV_REQUIRES aka_lcd aka_mpd aka_ui)
