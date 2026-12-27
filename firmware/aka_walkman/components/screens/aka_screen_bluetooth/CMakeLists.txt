set(srcs "")
if(CONFIG_AKA_BLE)
    set(srcs aka_screen_bluetooth.c aka_screen_bluetooth_idf.c)
endif()

idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS .
    PRIV_REQUIRES aka_ble aka_core aka_lcd aka_screen_extra aka_settings aka_ui esp_event)
