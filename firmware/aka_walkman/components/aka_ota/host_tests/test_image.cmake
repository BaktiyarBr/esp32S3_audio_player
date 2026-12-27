# Signs with the real tools/sign_image.py and verifies with OpenSSL.
find_package(OpenSSL REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
list(APPEND AKA_TEST_SOURCES
     "${AKA_COMPONENT_DIR}/aka_ota_image.c"
     "${AKA_COMPONENT_DIR}/aka_ota_files.c")
if(NOT TARGET aka_ota_test_tools)
    get_filename_component(aka_ota_project "${AKA_COMPONENT_DIR}/../.." ABSOLUTE)
    add_library(aka_ota_test_tools INTERFACE)
    target_compile_definitions(aka_ota_test_tools INTERFACE
        "AKA_PROJECT_DIR=\"${aka_ota_project}\""
        "AKA_PYTHON=\"${Python3_EXECUTABLE}\"")
endif()
list(APPEND AKA_TEST_LIBS aka_ota_test_tools OpenSSL::Crypto)
