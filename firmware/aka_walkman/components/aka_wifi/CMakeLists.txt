idf_component_register(SRCS
        aka_wifi_console.c
        aka_wifi_core.c
        aka_wifi_dns.c
        aka_wifi_driver.c
        aka_wifi_form.c
        aka_wifi_join.c
        aka_wifi_mask.c
        aka_wifi_net.c
        aka_wifi_portal_server.c
        aka_wifi_store.c
        aka_wifi_task.c
        aka_wifi_ui.c
    INCLUDE_DIRS include
    LDFRAGMENTS linker.lf
    PRIV_INCLUDE_DIRS .
    REQUIRES esp_common
    PRIV_REQUIRES aka_console aka_core aka_lcd aka_mode aka_settings aka_ui bt esp_event
                  esp_http_server esp_netif esp_timer esp_wifi lwip mdns nvs_flash
    # Built in as well as on the assets partition: an update of the program
    # alone still has the page.
    EMBED_TXTFILES "../../assets/aka_wifi/portal.html")

# The console echoes what is typed, passwords included: its echo goes through
# aka_wifi_mask.c, which shows them as ***.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=aka_console_out_input"
                      "-u __wrap_aka_console_out_input")
