idf_component_register(SRCS
        aka_hp_autoeq.c
        aka_hp_commands.c
        aka_hp_console.c
        aka_hp_json.c
        aka_hp_logic.c
        aka_hp_measure.c
        aka_hp_port_idf.c
        aka_hp_preamp.c
        aka_hp_profile.c
        aka_hp_screen.c
        aka_hp_sound.c
        aka_hp_store.c
        aka_hp_task.c
        aka_hp_wraps.c
    PRIV_INCLUDE_DIRS .
    PRIV_REQUIRES aka_audio aka_console aka_core aka_cs43131 aka_dsp aka_lcd aka_player
                  aka_sd aka_settings aka_ui esp_event esp_timer)

# The preamp is a sample loop in the audio feed task.
set_source_files_properties(aka_hp_preamp.c PROPERTIES COMPILE_OPTIONS -O2)

# aka_hp_wraps.c puts the preamp of a profile ahead of aka_dsp's equaliser, and
# learns when the equaliser is about to be changed and when a pause is asked for.
target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=aka_audio_set_process"
    "-Wl,--wrap=aka_dsp_set_eq_preset"
    "-Wl,--wrap=aka_dsp_set_eq_enabled"
    "-Wl,--wrap=aka_dsp_set_eq_band"
    "-Wl,--wrap=aka_player_pause")
