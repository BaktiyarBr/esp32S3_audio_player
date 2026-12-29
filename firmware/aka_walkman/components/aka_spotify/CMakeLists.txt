set(srcs "")
if(CONFIG_AKA_SPOTIFY)
    set(srcs aka_sp_ap.c aka_sp_audio.c aka_sp_blob.c aka_sp_console.c aka_sp_core.c
             aka_sp_cover.c aka_sp_crypto_psa.c aka_sp_dh.c aka_sp_jpeg.c aka_sp_mercury.c
             aka_sp_meta.c aka_sp_net.c aka_sp_pb.c aka_sp_play.c aka_sp_player.c
             aka_sp_rtos.c aka_sp_shannon.c aka_sp_spirc.c aka_sp_store.c aka_sp_text.c
             aka_sp_volume.c aka_sp_zeroconf.c)
endif()

idf_component_register(SRCS ${srcs}
    PRIV_INCLUDE_DIRS .
    PRIV_REQUIRES aka_audio aka_ble aka_codec aka_console aka_core aka_dsp aka_mode aka_player
                  aka_settings aka_ui aka_wifi esp-tls esp_event esp_http_client
                  esp_hw_support esp_rom esp_timer lwip mbedtls mdns)
