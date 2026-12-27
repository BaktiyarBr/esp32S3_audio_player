idf_component_register(SRCS
        aka_diag_console.c
        aka_diag_coredump.c
        aka_diag_crashfile.c
        aka_diag_culprit.c
        aka_diag_port.c
        aka_diag_record.c
        aka_diag_recover.c
        aka_diag_selftest.c
        aka_diag_sysinfo.c
        aka_diag_wdt.c
        aka_diag_wraps.c
    INCLUDE_DIRS include
    REQUIRES esp_common
    PRIV_REQUIRES aka_audio aka_console aka_core aka_cs43131 aka_lcd aka_player aka_power
        aka_screen_extra aka_sd aka_ui espcoredump esp_app_format esp_event esp_hw_support
        esp_mm esp_psram esp_system esp_timer fatfs sdmmc spi_flash xtensa)

# The watchdog's signs of life, the display's result and the fault event that the
# screens must not see come from other components' calls (aka_diag_wdt.c,
# aka_diag_wraps.c).
target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=audio_feed_step"
    "-Wl,--wrap=aka_player_engine_step"
    "-Wl,--wrap=aka_player_engine_handle"
    "-Wl,--wrap=aka_player_port_call"
    "-Wl,--wrap=aka_ui_core_wait_ms"
    "-Wl,--wrap=sdmmc_read_sectors"
    "-Wl,--wrap=aka_lcd_flush"
    "-Wl,--wrap=aka_extra_event")
