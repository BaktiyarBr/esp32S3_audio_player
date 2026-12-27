# The player's project gets all of it. The recovery app (firmware/recovery, which
# sets the build property AKA_OTA_RECOVERY) gets the checking and writing only.
idf_build_get_property(recovery AKA_OTA_RECOVERY)

set(srcs "")
if(CONFIG_AKA_OTA)
    set(srcs aka_ota_dma.c aka_ota_files.c aka_ota_flash.c aka_ota_image.c aka_ota_run.c
             aka_ota_slots.c aka_ota_target.c)
endif()
set(priv_requires app_update aka_sd bootloader_support esp_app_format esp_driver_dma esp_hal_dma
                  mbedtls)

if(NOT recovery)
    if(CONFIG_AKA_OTA)
        list(APPEND srcs aka_ota_app.c aka_ota_boot.c aka_ota_console.c aka_ota_screen.c)
    endif()
    if(CONFIG_AKA_OTA_SERIAL_PUT)
        list(APPEND srcs aka_ota_put.c aka_ota_put_console.c)
    endif()
    list(APPEND priv_requires aka_console aka_core aka_player aka_screen_extra aka_ui
         esp_adc esp_driver_uart esp_timer)
endif()

idf_component_register(SRCS ${srcs}
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS .
    REQUIRES esp_common esp_partition
    PRIV_REQUIRES ${priv_requires})

if(CONFIG_AKA_OTA)
    # The public key that updates are checked against is compiled in.
    set(project_root "${COMPONENT_DIR}/../..")
    set(public_key "${project_root}/keys/update_pub.pem")
    if(NOT EXISTS "${public_key}")
        execute_process(COMMAND bash "${project_root}/tools/make_test_key.sh" "${project_root}/keys"
                        RESULT_VARIABLE made)
        if(NOT made EQUAL 0)
            message(FATAL_ERROR "No ${public_key} and tools/make_test_key.sh failed.")
        endif()
    endif()

    # The DMA reset that hashing needs (aka_ota_dma.c).
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=gdma_connect"
                          "-u __wrap_gdma_connect")

    idf_build_get_property(python PYTHON)
    set(header "${CMAKE_CURRENT_BINARY_DIR}/aka_ota_pubkey.h")
    add_custom_command(OUTPUT "${header}"
        COMMAND ${python} "${COMPONENT_DIR}/tools/pem_to_point.py" "${public_key}" "${header}"
        DEPENDS "${public_key}" "${COMPONENT_DIR}/tools/pem_to_point.py"
        VERBATIM)
    add_custom_target(aka_ota_pubkey DEPENDS "${header}")
    add_dependencies(${COMPONENT_LIB} aka_ota_pubkey)
    target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

    if(CONFIG_AKA_OTA_SERIAL_PUT)
        add_custom_target(aka_ota_serial_put_warning ALL
            COMMAND ${CMAKE_COMMAND} -E echo
                "WARNING: test build with ota put: files can be written to the card over the serial console."
            VERBATIM)
    endif()

    # A test key is not secret: say so on every build.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${public_key}")
    file(STRINGS "${public_key}" test_key_marker REGEX "AKA TEST KEY")
    if(test_key_marker)
        add_custom_target(aka_ota_test_key_warning ALL
            COMMAND ${CMAKE_COMMAND} -E echo
                "WARNING: this firmware accepts updates signed with a TEST KEY. Replace keys/update_pub.pem with your own key before you rely on it (docs/ota.md)."
            VERBATIM)
    endif()
endif()
