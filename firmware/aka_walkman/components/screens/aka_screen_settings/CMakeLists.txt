idf_component_register(SRCS
        aka_konami.c
        aka_screen_settings.c
        aka_screen_settings_idf.c
        aka_screen_settings_values.c
    PRIV_INCLUDE_DIRS .
    PRIV_REQUIRES aka_core aka_lcd aka_settings aka_ui esp_app_format esp_event)
