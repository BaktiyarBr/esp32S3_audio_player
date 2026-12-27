set(srcs "")
if(CONFIG_AKA_STREAM)
    set(srcs aka_screen_stations.c aka_screen_stations_idf.c)
endif()

idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS .
    PRIV_REQUIRES aka_lcd aka_stream aka_ui)
