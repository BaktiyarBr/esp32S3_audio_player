idf_component_register(SRCS
        aka_console_builtins.c
        aka_console_exec.c
        aka_console_files.c
        aka_console_line.c
        aka_console_log.c
        aka_console_out.c
        aka_console_split.c
        aka_console_task.c
    INCLUDE_DIRS include
    PRIV_REQUIRES aka_core esp_app_format esp_driver_uart esp_timer)
