set(srcs "")
if(CONFIG_AKA_AMS_ANCS)
    set(srcs aka_ams.c aka_ancs.c aka_phone.c aka_phone_ams.c aka_phone_ancs.c
             aka_phone_console.c aka_phone_gate.c aka_phone_gatt.c aka_phone_link.c
             aka_phone_screens.c)
endif()

idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS .
    PRIV_REQUIRES aka_ble aka_console aka_core aka_dsp aka_player aka_settings aka_ui bt
        esp_event esp_timer)

if(CONFIG_AKA_AMS_ANCS)
    # nimble_port_run: to work in aka_ble's host task while it runs
    # (aka_phone_link.c). aka_console_register: to add "ams" to aka_ble's `ble`
    # command (aka_phone_console.c). Neither component has a call for it.
    target_link_libraries(${COMPONENT_LIB} INTERFACE
                          "-Wl,--wrap=nimble_port_run" "-u __wrap_nimble_port_run"
                          "-Wl,--wrap=aka_console_register" "-u __wrap_aka_console_register")
endif()
