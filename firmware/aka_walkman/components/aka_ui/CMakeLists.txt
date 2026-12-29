idf_component_register(SRCS
        aka_look.c
        aka_look_icons.c
        aka_look_rows.c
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
    PRIV_INCLUDE_DIRS .
    REQUIRES aka_core aka_lcd
    PRIV_REQUIRES aka_console aka_input aka_power aka_sd esp_event esp_timer)

# aka_lcd_priv.h: clipped text is drawn on the framebuffer itself. Added
# here because idf_component_register warns about another component's folder.
target_include_directories(${COMPONENT_LIB} PRIVATE "${COMPONENT_DIR}/../aka_lcd")

# Screens are drawn at the clock aka_pm leaves an idle player (80 MHz), within
# 20 ms: -Og is too slow for that.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
