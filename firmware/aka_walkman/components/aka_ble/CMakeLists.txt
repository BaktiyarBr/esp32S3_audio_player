set(srcs "")
if(CONFIG_AKA_BLE)
    set(srcs aka_ble_adv.c aka_ble_bonds.c aka_ble_console.c aka_ble_control.c aka_ble_dfu.c
             aka_ble_gatt.c aka_ble_install.c aka_ble_policy.c aka_ble_records.c
             aka_ble_stack.c aka_ble_store.c)
endif()

idf_component_register(SRCS ${srcs}
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS .
    REQUIRES esp_common esp_event
    PRIV_REQUIRES aka_console aka_core aka_ota aka_player aka_settings bt esp_app_format
        esp_partition esp_timer nvs_flash)

if(CONFIG_AKA_BLE AND CONFIG_AKA_OTA)
    # So that an update from the card and one over Bluetooth never write the
    # flash at the same time (aka_ble_install.c).
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=aka_ota_run"
                          "-u __wrap_aka_ota_run")
endif()
