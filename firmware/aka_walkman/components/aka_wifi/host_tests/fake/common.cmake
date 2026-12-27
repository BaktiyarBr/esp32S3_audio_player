# The plain C of aka_wifi on the fake board of fake_wifi.c.
list(APPEND AKA_TEST_SOURCES
     "${AKA_COMPONENT_DIR}/aka_wifi_store.c"
     "${AKA_COMPONENT_DIR}/aka_wifi_core.c"
     "${AKA_COMPONENT_DIR}/aka_wifi_join.c"
     "${AKA_COMPONENT_DIR}/aka_wifi_mask.c"
     "${AKA_COMPONENT_DIR}/../aka_settings/aka_settings_registry.c"
     "${tests_dir}/fake/fake_wifi.c")
list(APPEND AKA_TEST_INCLUDES
     "${tests_dir}/fake"
     "${AKA_COMPONENT_DIR}/../aka_settings/include"
     "${AKA_COMPONENT_DIR}/../aka_console/include")
