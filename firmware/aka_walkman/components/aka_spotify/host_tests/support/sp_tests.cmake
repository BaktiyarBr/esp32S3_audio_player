# Shared by the receiver's host tests: OpenSSL instead of PSA Crypto, the
# headers of the interfaces used, and the sanitizers.
find_package(OpenSSL REQUIRED)
if(NOT TARGET aka_sp_test_tools)
    get_filename_component(aka_sp_components "${AKA_COMPONENT_DIR}/.." ABSOLUTE)
    add_library(aka_sp_test_tools INTERFACE)
    target_include_directories(aka_sp_test_tools INTERFACE
        "${aka_sp_components}/aka_player/include"
        "${aka_sp_components}/aka_codec/include"
        "${AKA_COMPONENT_DIR}/host_tests/support")
    target_compile_options(aka_sp_test_tools INTERFACE
        -fsanitize=address,undefined -fno-sanitize-recover=all -g)
    target_link_options(aka_sp_test_tools INTERFACE -fsanitize=address,undefined)
    target_link_libraries(aka_sp_test_tools INTERFACE OpenSSL::Crypto)
endif()
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/host_tests/support/sp_host_crypto.c")
list(APPEND AKA_TEST_LIBS aka_sp_test_tools)
