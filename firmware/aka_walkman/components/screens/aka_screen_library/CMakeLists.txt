idf_component_register(SRCS
        browse_actions.c
        browse_console.c
        browse_data.c
        browse_draw.c
        browse_fav.c
        browse_letter.c
        browse_lines.c
        browse_picker.c
        browse_play.c
        browse_playlists.c
        browse_port.c
        browse_screens.c
        browse_view.c
    PRIV_INCLUDE_DIRS .
    PRIV_REQUIRES aka_console aka_core aka_lcd aka_library aka_player aka_sd aka_ui esp_event)
