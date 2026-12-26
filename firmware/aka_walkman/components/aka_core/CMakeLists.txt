set(srcs
    aka_assets.c
    aka_core_modules.c
    aka_events.c
    aka_i2c.c
    aka_registry.c
    aka_shutdown.c
    aka_shutdown_port.c)

if(CONFIG_AKA_DEBUG_I2C_SCAN)
    list(APPEND srcs aka_i2c_scan.c)
endif()

idf_component_register(SRCS ${srcs}
    INCLUDE_DIRS include
    REQUIRES esp_driver_i2c esp_event
    PRIV_REQUIRES esp_timer joltwallet__littlefs)

# Every component that uses aka_core sees board_pins.h. Added here because the
# file lives in main/, which idf_component_register would warn about.
target_include_directories(${COMPONENT_LIB} PUBLIC "${COMPONENT_DIR}/../../main")
