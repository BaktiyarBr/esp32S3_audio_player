include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
get_filename_component(tools_dir "${AKA_COMPONENT_DIR}/../../tools" ABSOLUTE)
if(NOT TARGET aka_dsd_tools)
    add_library(aka_dsd_tools INTERFACE)
    target_compile_definitions(aka_dsd_tools INTERFACE
        TOOLS_DIR="${tools_dir}" PYTHON="${Python3_EXECUTABLE}")
endif()
list(APPEND AKA_TEST_LIBS aka_dsd_tools)
