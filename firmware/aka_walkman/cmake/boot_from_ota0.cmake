# The factory partition is the 1 MB recovery app. ESP-IDF would flash the main
# firmware there by default, so point "flash" and "app-flash" at ota_0 and
# flash an otadata image that selects it.
partition_table_get_partition_info(aka_default_offset "--partition-boot-default" "offset")
partition_table_get_partition_info(aka_ota0_offset "--partition-name ota_0" "offset")

idf_build_get_property(aka_python PYTHON)
idf_build_get_property(aka_build_dir BUILD_DIR)

set(aka_otadata "${aka_build_dir}/otadata_ota0.bin")
add_custom_command(OUTPUT "${aka_otadata}"
    COMMAND ${aka_python} "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_otadata.py" "${aka_otadata}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_otadata.py"
    VERBATIM)
add_custom_target(aka_otadata_ota0 ALL DEPENDS "${aka_otadata}")
add_dependencies(flash aka_otadata_ota0)

# Each flash target keeps its images in three list properties; the app is the
# only image at the default boot offset.
set(aka_app_moved FALSE)
foreach(target flash app-flash otadata-flash)
    foreach(property FLASH_FILE FLASH_ENTRY IMAGES)
        get_target_property(entries ${target} ${property})
        if(NOT entries)
            continue()
        endif()
        set(updated "")
        foreach(entry IN LISTS entries)
            set(before "${entry}")
            string(REPLACE "\"${aka_default_offset}\"" "\"${aka_ota0_offset}\"" entry "${entry}")
            string(REGEX REPLACE "^${aka_default_offset} " "${aka_ota0_offset} " entry "${entry}")
            if(NOT entry STREQUAL before)
                set(aka_app_moved TRUE)
            endif()
            string(REPLACE "ota_data_initial.bin" "otadata_ota0.bin" entry "${entry}")
            list(APPEND updated "${entry}")
        endforeach()
        set_target_properties(${target} PROPERTIES ${property} "${updated}")
    endforeach()
endforeach()

if(NOT aka_app_moved)
    message(FATAL_ERROR "Could not move the app image to ota_0; ESP-IDF's flash targets changed.")
endif()
