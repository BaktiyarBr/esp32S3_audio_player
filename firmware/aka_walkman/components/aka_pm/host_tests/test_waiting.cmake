list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_pm_waiting.c"
                             "${AKA_COMPONENT_DIR}/aka_pm_policy.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/test_waiting/include"
                              "${AKA_COMPONENT_DIR}/../aka_ble/include"
                              "${AKA_COMPONENT_DIR}/../aka_cs43131/include"
                              "${AKA_COMPONENT_DIR}/../aka_wifi/include")
