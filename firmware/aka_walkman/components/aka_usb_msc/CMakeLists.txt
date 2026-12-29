set(srcs)
if(CONFIG_AKA_USB_MSC)
    list(APPEND srcs
        aka_msc_bot.c
        aka_msc_card.c
        aka_msc_dirty.c
        aka_msc_guard.c
        aka_msc_mode.c
        aka_msc_pipe.c
        aka_msc_pm.c
        aka_msc_screen.c
        aka_msc_session.c
        aka_msc_split.c
        aka_msc_usb.c
        aka_msc_writers.c)
endif()

idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS . tusb_config
    PRIV_REQUIRES aka_ble aka_core aka_cs43131 aka_lcd aka_library aka_mode aka_player aka_power aka_sd
        aka_ui aka_wifi esp_driver_sdmmc esp_event esp_hw_support esp_pm fatfs sdmmc)

# TinyUSB takes its configuration from a tusb_config.h that another component
# gives it. There is one build of it, so only one component may give one.
idf_build_get_property(components BUILD_COMPONENTS)
if(NOT "aka_usb_audio" IN_LIST components)
    idf_component_get_property(tinyusb_lib espressif__tinyusb COMPONENT_LIB)
    target_include_directories(${tinyusb_lib} PRIVATE "${COMPONENT_DIR}/tusb_config")
endif()

if(CONFIG_AKA_USB_MSC)
    # aka_sd_port.h: the mount is wrapped (aka_msc_guard.c). Added here because
    # idf_component_register warns about another component's folder.
    target_include_directories(${COMPONENT_LIB} PRIVATE "${COMPONENT_DIR}/../aka_sd")
    # The source picker offers a sound card only if there is one
    # (aka_msc_screen.c).
    target_include_directories(${COMPONENT_LIB} PRIVATE
        "${COMPONENT_DIR}/../screens/aka_screen_extra"
        "${COMPONENT_DIR}/../screens/aka_screen_extra/include")
    if(NOT CONFIG_AKA_USB_AUDIO)
        target_link_libraries(${COMPONENT_LIB} INTERFACE
            "-Wl,--wrap=aka_extra_port_sources" "-u __wrap_aka_extra_port_sources")
    endif()
    # The CPU stays at full speed while the computer has the card
    # (aka_msc_pm.c).
    target_include_directories(${COMPONENT_LIB} PRIVATE "${COMPONENT_DIR}/../aka_pm")
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=aka_pm_max_mhz"
                          "-u __wrap_aka_pm_max_mhz")
    # The descriptor callbacks are wrapped so that another USB role can define
    # them too (aka_msc_usb.c).
    foreach(symbol aka_sd_mount aka_sd_is_mounted aka_sd_port_fs_mount
                   tud_descriptor_device_cb tud_descriptor_configuration_cb
                   tud_descriptor_string_cb)
        target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${symbol}"
                              "-u __wrap_${symbol}")
    endforeach()
endif()
