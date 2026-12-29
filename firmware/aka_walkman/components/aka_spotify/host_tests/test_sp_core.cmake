include("${AKA_COMPONENT_DIR}/host_tests/support/sp_tests.cmake")
foreach(part ap core dh mercury meta pb play shannon spirc text volume)
    list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_sp_${part}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/host_tests/support/sp_fake.c"
     "${AKA_COMPONENT_DIR}/host_tests/support/sp_server.c")
