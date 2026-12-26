idf_component_register(SRCS
        aka_sd.c
        aka_sd_bench.c
        aka_sd_events.c
        aka_sd_idf.c
        aka_sd_module.c
        aka_sd_path.c
        aka_sd_read.c
    INCLUDE_DIRS include
    PRIV_REQUIRES aka_core esp_driver_sdmmc sdmmc fatfs vfs esp_event esp_timer)
