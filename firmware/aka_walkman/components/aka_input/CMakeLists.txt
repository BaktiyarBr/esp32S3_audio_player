idf_component_register(SRCS
        aka_input_console.c
        aka_input_encoder.c
        aka_input_engine.c
        aka_input_hw.c
        aka_input_keys.c
        aka_input_lock.c
        aka_input_task.c
    INCLUDE_DIRS include
    REQUIRES aka_core
    PRIV_REQUIRES aka_console aka_power esp_adc esp_driver_gpio esp_event esp_timer)
