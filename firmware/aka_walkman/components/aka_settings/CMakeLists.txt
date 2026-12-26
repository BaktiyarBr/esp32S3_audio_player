idf_component_register(SRCS
        aka_settings_builtin.c
        aka_settings_console.c
        aka_settings_eq.c
        aka_settings_idf.c
        aka_settings_nvs.c
        aka_settings_queue.c
        aka_settings_registry.c
        aka_settings_resume.c
        aka_settings_state.c
        aka_settings_store.c
        aka_settings_wrap.c
        aka_str.c
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS .
    REQUIRES aka_core
    PRIV_REQUIRES aka_audio aka_console aka_cs43131 aka_dsp aka_lcd aka_player aka_sd
                  esp_event esp_hw_support esp_timer nvs_flash)

# aka_player_priv.h: resume moves the queue's cursor. aka_player_report.h: the
# call that every started track goes through. Added here because
# idf_component_register warns about another component's folder.
target_include_directories(${COMPONENT_LIB} PRIVATE "${COMPONENT_DIR}/../aka_player")

# aka_settings_wrap.c learns of a started track, of the gapless option and of
# the gain, and puts the gain back before a stream starts.
target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=aka_player_report_describe"
    "-Wl,--wrap=aka_player_set_gapless"
    "-Wl,--wrap=aka_cs43131_set_gain"
    "-Wl,--wrap=aka_cs43131_set_format")
