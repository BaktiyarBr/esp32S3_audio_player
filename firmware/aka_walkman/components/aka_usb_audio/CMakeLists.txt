set(srcs)
if(CONFIG_AKA_USB_AUDIO)
    list(APPEND srcs
        aka_uac_class.c
        aka_uac_ctrl.c
        aka_uac_desc.c
        aka_uac_feeder.c
        aka_uac_flow.c
        aka_uac_formats.c
        aka_uac_mode.c
        aka_uac_port.c
        aka_uac_screen.c
        aka_uac_sink.c
        aka_uac_stream.c
        aka_uac_usb.c)
endif()

idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS . tusb_config
    PRIV_REQUIRES aka_audio aka_ble aka_console aka_core aka_cs43131 aka_dsp aka_lcd aka_mode
        aka_player aka_power aka_sd aka_settings aka_ui aka_wifi
        esp_driver_i2s esp_event esp_hw_support esp_pm soc)

# TinyUSB takes its configuration from a tusb_config.h that another component
# gives it. aka_usb_msc leaves its own out when this component is in the build.
idf_component_get_property(tinyusb_lib espressif__tinyusb COMPONENT_LIB)
target_include_directories(${tinyusb_lib} PRIVATE "${COMPONENT_DIR}/tusb_config")

# TinyUSB takes one application driver hook. With the USB storage role in the
# image, its hook gets another name and aka_uac_usb.c calls it when this mode is
# off. After the whole project, when that component's library exists.
idf_build_get_property(components BUILD_COMPONENTS)
if(CONFIG_AKA_USB_AUDIO AND "aka_usb_msc" IN_LIST components)
    function(aka_usb_audio_share_driver_hook)
        idf_component_get_property(msc_lib aka_usb_msc COMPONENT_LIB)
        target_compile_definitions(${msc_lib} PRIVATE
            usbd_app_driver_get_cb=aka_msc_usbd_app_driver_get_cb)
    endfunction()
    cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL aka_usb_audio_share_driver_hook)
endif()
