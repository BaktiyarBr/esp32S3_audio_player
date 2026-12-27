idf_component_register(SRCS
        aka_mode_console.c
        aka_mode_core.c
        aka_mode_port.c
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS .
    REQUIRES aka_core esp_common
    PRIV_REQUIRES aka_console aka_player aka_settings aka_ui esp_event esp_timer)

# aka_settings_priv.h: the position is saved before a switch, not at the next
# tick. Added here because idf_component_register warns about another
# component's folder.
target_include_directories(${COMPONENT_LIB} PRIVATE "${COMPONENT_DIR}/../aka_settings")
