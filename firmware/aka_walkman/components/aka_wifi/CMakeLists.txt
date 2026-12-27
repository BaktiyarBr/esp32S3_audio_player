set(srcs "")
set(fragments "")
set(page "")
if(CONFIG_AKA_WIFI)
    set(srcs aka_wifi_console.c aka_wifi_core.c aka_wifi_dns.c aka_wifi_driver.c aka_wifi_form.c
             aka_wifi_join.c aka_wifi_mask.c aka_wifi_net.c aka_wifi_portal_server.c
             aka_wifi_store.c aka_wifi_task.c aka_wifi_ui.c)
    set(fragments linker.lf)
    # Built in as well as on the assets partition: an update of the program alone
    # still has the page.
    set(page "../../assets/aka_wifi/portal.html")
endif()

idf_component_register(SRCS ${srcs}
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS .
    LDFRAGMENTS ${fragments}
    REQUIRES esp_common
    PRIV_REQUIRES aka_console aka_core aka_lcd aka_mode aka_settings aka_ui bt esp_event
                  esp_http_server esp_netif esp_pm esp_timer esp_wifi lwip mdns nvs_flash
    EMBED_TXTFILES ${page})

if(CONFIG_AKA_WIFI)
    # The console echoes what is typed, passwords included: its echo goes through
    # aka_wifi_mask.c, which shows them as ***.
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=aka_console_out_input"
                          "-u __wrap_aka_console_out_input")
endif()
