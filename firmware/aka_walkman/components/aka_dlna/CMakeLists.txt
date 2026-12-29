set(srcs "")
if(CONFIG_AKA_DLNA)
    set(srcs aka_dlna_av.c aka_dlna_desc.c aka_dlna_didl.c aka_dlna_gena.c aka_dlna_get.c
             aka_dlna_http.c aka_dlna_play.c aka_dlna_rtos.c aka_dlna_server.c
             aka_dlna_service.c aka_dlna_source.c aka_dlna_ssdp.c aka_dlna_ui.c
             aka_dlna_volume.c aka_dlna_xml.c)
endif()

idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS .
    PRIV_REQUIRES aka_ble aka_codec aka_core aka_dsp aka_lcd aka_mode aka_player aka_power aka_sd aka_settings
                  aka_stream aka_ui aka_wifi esp_event esp_http_client esp_hw_support
                  esp_netif esp_system esp_timer lwip mbedtls)
