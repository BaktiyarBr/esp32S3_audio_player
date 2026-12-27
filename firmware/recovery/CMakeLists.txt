# The recovery app: lives in the 1 MB factory partition and installs a signed
# image from the SD card (docs/ota.md). It shares the player's components.
cmake_minimum_required(VERSION 3.22)

set(AKA_PLAYER_DIR "${CMAKE_CURRENT_LIST_DIR}/../aka_walkman")
set(AKA_COMPONENTS "${AKA_PLAYER_DIR}/components")
set(EXTRA_COMPONENT_DIRS
    "${AKA_COMPONENTS}/aka_console"
    "${AKA_COMPONENTS}/aka_core"
    "${AKA_COMPONENTS}/aka_lcd"
    "${AKA_COMPONENTS}/aka_ota"
    "${AKA_COMPONENTS}/aka_sd"
    "${AKA_COMPONENTS}/fatfs")
set(SDKCONFIG_DEFAULTS
    "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults"
    "${AKA_COMPONENTS}/aka_console/sdkconfig.defaults"
    "${AKA_COMPONENTS}/aka_sd/sdkconfig.defaults")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(AKA_OTA_RECOVERY 1) # aka_ota: checking and writing only
idf_build_set_property(MINIMAL_BUILD ON)
project(recovery)

aka_link_modules()

# "idf.py flash" here writes the recovery app and nothing else: a blank otadata
# would make the board start recovery instead of the player from then on, and the
# bootloader and partition table are the player's to write.
foreach(property FLASH_FILE FLASH_ENTRY IMAGES)
    get_target_property(entries flash ${property})
    if(entries)
        list(FILTER entries EXCLUDE REGEX "ota_data_initial|bootloader|partition[-_]table")
        set_target_properties(flash PROPERTIES ${property} "${entries}")
    endif()
endforeach()
