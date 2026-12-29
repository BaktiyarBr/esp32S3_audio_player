cmake_minimum_required(VERSION 3.22)

# Defaults: the shared file, then every component's own sdkconfig.defaults in
# sorted order. Add Kconfig options in your component, not in the shared file.
file(GLOB_RECURSE aka_component_defaults CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_LIST_DIR}/components/sdkconfig.defaults")
list(SORT aka_component_defaults)
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults" ${aka_component_defaults})

# Screens live one level deeper: components/screens/aka_screen_<name>/
if(IS_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/components/screens")
    set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/components/screens")
endif()
# Reconfigure when a component folder appears or disappears.
file(GLOB aka_component_folders CONFIGURE_DEPENDS LIST_DIRECTORIES true
     "${CMAKE_CURRENT_LIST_DIR}/components/*"
     "${CMAKE_CURRENT_LIST_DIR}/components/screens/*")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(aka_walkman)

aka_link_modules()

littlefs_create_partition_image(assets "${CMAKE_CURRENT_SOURCE_DIR}/assets" FLASH_IN_PROJECT)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/boot_from_ota0.cmake")
