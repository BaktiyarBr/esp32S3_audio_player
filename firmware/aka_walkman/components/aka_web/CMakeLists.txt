set(srcs "")
set(fragments "")
set(pages "")
if(CONFIG_AKA_WEB)
    set(srcs aka_web_access.c aka_web_api.c aka_web_dav.c aka_web_davxml.c aka_web_files.c
             aka_web_http.c aka_web_json.c aka_web_net.c aka_web_path.c aka_web_screen.c
             aka_web_server.c aka_web_spelled.c aka_web_static.c aka_web_store.c
             aka_web_transfer.c
             aka_web_update.c)
    set(fragments linker.lf)
    # Built in as well as on the assets partition: an update of the program alone
    # still has the pages.
    set(web "../../assets/web")
    set(pages "${web}/index.html" "${web}/app.js" "${web}/style.css")
endif()

idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS .
    LDFRAGMENTS ${fragments}
    REQUIRES esp_common
    PRIV_REQUIRES aka_core aka_dsp aka_lcd aka_library aka_mode aka_ota aka_player aka_power
                  aka_screen_extra aka_sd aka_settings aka_ui aka_wifi esp_app_format esp_event
                  esp_http_server esp_netif esp_pm esp_timer esp_wifi fatfs lwip vfs
    EMBED_TXTFILES ${pages})

if(CONFIG_AKA_WEB)
    # The Wi-Fi setup page wants port 80 for itself: aka_web_server.c gives it up
    # as soon as somebody else starts a server there.
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=httpd_start"
                          "-Wl,--wrap=httpd_stop" "-u __wrap_httpd_start"
                          "-u __wrap_httpd_stop")
endif()
