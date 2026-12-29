idf_component_register(SRCS
        aka_hp_autoeq.c
        aka_hp_commands.c
        aka_hp_console.c
        aka_hp_dsd.c
        aka_hp_gate.c
        aka_hp_json.c
        aka_hp_logic.c
        aka_hp_measure.c
        aka_hp_port_idf.c
        aka_hp_preamp.c
        aka_hp_profile.c
        aka_hp_screen.c
        aka_hp_sound.c
        aka_hp_standby.c
        aka_hp_store.c
        aka_hp_task.c
        aka_hp_wraps.c
    PRIV_INCLUDE_DIRS .
    PRIV_REQUIRES aka_audio aka_console aka_core aka_cs43131 aka_dsp aka_lcd aka_player
                  aka_pm aka_sd aka_settings aka_ui esp_event esp_timer)

# The preamp is a sample loop in the audio feed task.
set_source_files_properties(aka_hp_preamp.c PROPERTIES COMPILE_OPTIONS -O2)

# aka_hp_wraps.c puts the preamp of a profile ahead of aka_dsp's equaliser, and
# learns when a pause is asked for. aka_hp_dsd.c puts that preamp on the DAC's
# DSD volume, which the preamp stage does not reach. aka_hp_standby.c keeps the
# plug detection alive over aka_pm's idle power-down and holds a wake until gain
# and volume are right. aka_hp_gate.c sees every register write (single ones
# here, lists through aka_hp_dsd.c) and holds a level down until it is earned.
target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=aka_audio_set_process"
    "-Wl,--wrap=cs43131_write_list"
    "-Wl,--wrap=cs43131_write"
    "-Wl,--wrap=aka_player_pause"
    "-Wl,--wrap=aka_pm_dac_down"
    "-Wl,--wrap=aka_pm_dac_up"
    "-Wl,--wrap=aka_cs43131_power_down"
    "-Wl,--wrap=aka_cs43131_port_set_reset")
