idf_component_register(SRCS
        aka_cs43131.c
        aka_cs43131_console.c
        aka_cs43131_control.c
        aka_cs43131_format.c
        aka_cs43131_hp.c
        aka_cs43131_port_idf.c
        aka_cs43131_regs.c
    INCLUDE_DIRS include
    PRIV_REQUIRES aka_console aka_core esp_driver_gpio esp_driver_i2c esp_rom)
