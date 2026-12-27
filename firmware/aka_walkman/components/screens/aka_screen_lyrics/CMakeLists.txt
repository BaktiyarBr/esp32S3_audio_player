set(srcs)
if(CONFIG_AKA_LYRICS) # aka_lyrics' option
    list(APPEND srcs aka_screen_lyrics.c)
endif()

idf_component_register(SRCS ${srcs}
    PRIV_REQUIRES aka_core aka_lcd aka_lyrics aka_ui)
