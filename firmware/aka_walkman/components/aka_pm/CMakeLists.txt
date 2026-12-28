idf_component_register(SRCS
        aka_pm_battery.c
        aka_pm_console.c
        aka_pm_dac.c
        aka_pm_hw.c
        aka_pm_policy.c
        aka_pm_sleep.c
        aka_pm_task.c
        aka_pm_waiting.c
        aka_pm_wraps.c
    PRIV_REQUIRES aka_audio aka_ble aka_console aka_core aka_cs43131 aka_dsp aka_input
        aka_lcd aka_ota aka_player aka_power aka_settings aka_ui aka_web aka_wifi
        esp_driver_gpio esp_driver_uart esp_event esp_hw_support esp_pm esp_timer)

# aka_pm_wraps.c: the DAC comes back before it is used, the frequency is set
# before the audio engine locks it, every volume goes through the battery limit,
# every gauge reading is seen, the console holds off sleep, the setting
# bl_timeout also answers to backlight_timeout, and the key ladders have one
# reader at a time.
target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=aka_cs43131_mute"
    "-Wl,--wrap=aka_cs43131_set_volume_db"
    "-Wl,--wrap=cs43131_read_id"
    "-Wl,--wrap=aka_audio_port_pm_lock"
    "-Wl,--wrap=aka_console_execute"
    "-Wl,--wrap=aka_settings_set_text"
    "-Wl,--wrap=aka_settings_show"
    "-Wl,--wrap=aka_dsp_set_volume"
    "-Wl,--wrap=aka_player_set_volume_handler"
    "-Wl,--wrap=aka_power_monitor_poll"
    "-Wl,--wrap=aka_input_port_ladder_read")
