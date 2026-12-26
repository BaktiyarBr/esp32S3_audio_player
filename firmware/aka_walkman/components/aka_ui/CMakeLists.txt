idf_component_register(SRCS
        aka_ui_api.c
        aka_ui_console.c
        aka_ui_core.c
        aka_ui_icons.c
        aka_ui_list.c
        aka_ui_marquee.c
        aka_ui_overlay.c
        aka_ui_registry.c
        aka_ui_status.c
        aka_ui_task.c
        aka_ui_text.c
        screens/demo.c
        screens/menu.c
    INCLUDE_DIRS include
    # aka_lcd_priv.h: text is clipped by drawing it into a spare framebuffer.
    PRIV_INCLUDE_DIRS . ../aka_lcd
    REQUIRES aka_core aka_lcd
    PRIV_REQUIRES aka_console aka_input aka_power aka_sd esp_event esp_timer)
