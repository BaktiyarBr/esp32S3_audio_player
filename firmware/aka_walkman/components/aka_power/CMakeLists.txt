idf_component_register(SRCS
        aka_power_battery.c
        aka_power_console.c
        aka_power_gauge.c
        aka_power_hw.c
        aka_power_key.c
        aka_power_monitor.c
        aka_power_off.c
        aka_power_task.c
    INCLUDE_DIRS include
    REQUIRES aka_core
    PRIV_REQUIRES aka_console esp_driver_gpio esp_driver_i2c esp_event esp_timer)
